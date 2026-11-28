/** @file Router.cpp - Dual-layer A* pathfinding for orthogonal conveyor belts and overhead water pipes. */
#include "optimizer/Router.h"
#include "core/Debug.h"
#include <queue>
#include <algorithm>
#include <cmath>
#include <numeric>
#include <unordered_map>
#include <unordered_set>
#include <limits>

struct CellState {
    uint16_t flags = 0;
    static constexpr uint16_t BELT_BUILDING = 1u << 0;
    static constexpr uint16_t PIPE_BUILDING = 1u << 1;
    static constexpr uint16_t HORZ_BELT     = 1u << 2;
    static constexpr uint16_t VERT_BELT     = 1u << 3;
    static constexpr uint16_t TURN_BELT     = 1u << 4;
    static constexpr uint16_t HORZ_PIPE     = 1u << 5;
    static constexpr uint16_t VERT_PIPE     = 1u << 6;
    static constexpr uint16_t TURN_PIPE     = 1u << 7;

    bool hasBuilding(TransportKind kind) const {
        return (flags & (kind == TransportKind::Pipe ? PIPE_BUILDING : BELT_BUILDING)) != 0;
    }
    bool hasHorz(TransportKind kind) const {
        return (flags & (kind == TransportKind::Pipe ? HORZ_PIPE : HORZ_BELT)) != 0;
    }
    bool hasVert(TransportKind kind) const {
        return (flags & (kind == TransportKind::Pipe ? VERT_PIPE : VERT_BELT)) != 0;
    }
    bool hasTurn(TransportKind kind) const {
        return (flags & (kind == TransportKind::Pipe ? TURN_PIPE : TURN_BELT)) != 0;
    }
    void setBeltBuilding() { flags |= BELT_BUILDING; }
    void setPipeBuilding() { flags |= PIPE_BUILDING; }
    void setHorz(TransportKind kind) { flags |= (kind == TransportKind::Pipe ? HORZ_PIPE : HORZ_BELT); }
    void setVert(TransportKind kind) { flags |= (kind == TransportKind::Pipe ? VERT_PIPE : VERT_BELT); }
    void setTurn(TransportKind kind) { flags |= (kind == TransportKind::Pipe ? TURN_PIPE : TURN_BELT); }
};

struct AState {
    int x, y;
    int dir; // 0=None, 1=Horz, 2=Vert
    float g, f;
    bool operator>(const AState& o) const { return f > o.f; }
};

std::vector<RoutedNet> Router::routeAll(const std::vector<FacilityNode>& nodes,
                                        const std::vector<LogicNet>& nets,
                                        int gridW, int gridH,
                                        float bendWeight,
                                        bool enableDynamicPorts,
                                        RouteCache* cache) {
    DEBUG_LOG("ROUTER", "Starting routing for " << nets.size() << " nets on " << gridW << "x" << gridH << " grid");

    const int maxW = gridW;
    const int maxH = gridH;
    const int stateCount = maxW * maxH * 3;

    auto cellIdx = [maxW](int x, int y) { return y * maxW + x; };
    auto stateIdx = [maxW](int x, int y, int dir) { return (y * maxW + x) * 3 + dir; };

    std::vector<RoutedNet> results(nets.size());
    std::vector<CellState> gridMap(maxW * maxH);

    std::unordered_map<int, const FacilityNode*> nodeById;
    nodeById.reserve(nodes.size());
    for (const auto& n : nodes) {
        nodeById[n.id] = &n;
        const bool blocksBelt = !isBeltBridgeType(n.typeId);
        const bool blocksPipe = !isPipeBridgeType(n.typeId);
        if (blocksBelt || blocksPipe) {
            for (int y = n.y; y < n.y + n.getH(); y++) {
                for (int x = n.x; x < n.x + n.getW(); x++) {
                    if (y >= 0 && y < maxH && x >= 0 && x < maxW) {
                        auto& cell = gridMap[cellIdx(x, y)];
                        if (blocksBelt) cell.setBeltBuilding();
                        if (blocksPipe) cell.setPipeBuilding();
                    }
                }
            }
        }
    }

    std::vector<int> netOrder(nets.size());
    std::iota(netOrder.begin(), netOrder.end(), 0);
    std::sort(netOrder.begin(), netOrder.end(), [&nets, &nodeById](int a, int b) {
        const auto* aSrc = nodeById[nets[a].srcId];
        const auto* aDst = nodeById[nets[a].dstId];
        const auto* bSrc = nodeById[nets[b].srcId];
        const auto* bDst = nodeById[nets[b].dstId];
        float distA = (aSrc && aDst) ? std::abs(aSrc->centerX() - aDst->centerX()) + std::abs(aSrc->centerY() - aDst->centerY()) : 0;
        float distB = (bSrc && bDst) ? std::abs(bSrc->centerX() - bDst->centerX()) + std::abs(bSrc->centerY() - bDst->centerY()) : 0;
        return distA < distB; // Shortest manhattan distance first
    });

    for (size_t i = 0; i < nets.size(); i++) {
        results[i].netIdx = (int)i;
        results[i].success = false;
        results[i].transport = nets[i].transport;
    }

    // Helper to hash std::pair<int, int> for unordered containers
    struct PairHash {
        std::size_t operator()(const std::pair<int, int>& p) const {
            std::size_t h1 = std::hash<int>{}(p.first);
            std::size_t h2 = std::hash<int>{}(p.second);
            return h1 ^ (h2 << 1);
        }
    };

    struct PortUseKey {
        int nodeId;
        int portIdx;
        bool isOutput;

        bool operator==(const PortUseKey& other) const {
            return nodeId == other.nodeId && portIdx == other.portIdx && isOutput == other.isOutput;
        }
    };

    struct PortUseKeyHash {
        std::size_t operator()(const PortUseKey& k) const {
            std::size_t h1 = std::hash<int>{}(k.nodeId);
            std::size_t h2 = std::hash<int>{}(k.portIdx);
            std::size_t h3 = std::hash<bool>{}(k.isOutput);
            return h1 ^ (h2 << 1) ^ (h3 << 2);
        }
    };

    std::unordered_map<std::pair<int, int>, std::string, PairHash> srcPortItem;
    std::unordered_map<std::pair<int, int>, std::string, PairHash> dstPortItem;
    srcPortItem.reserve(nets.size());
    dstPortItem.reserve(nets.size());

    for (const auto& n : nets) {
        if (n.srcPortIdx != -1) srcPortItem[{n.srcId, n.srcPortIdx}] = n.itemId;
        if (n.dstPortIdx != -1) dstPortItem[{n.dstId, n.dstPortIdx}] = n.itemId;
    }

    std::unordered_set<PortUseKey, PortUseKeyHash> usedPorts;
    usedPorts.reserve(nets.size() * 4 + 1);

    for (int netIdx : netOrder) {
        const auto& net = nets[netIdx];
        const TransportKind netKind = net.transport;
        const FacilityNode* src = nodeById[net.srcId];
        const FacilityNode* dst = nodeById[net.dstId];
        if (!src || !dst) continue;

        auto srcOuts = src->getWorldOutputs();
        auto dstIns = dst->getWorldInputs();
        auto hasSameAxisLine = [netKind](const CellState& cell, int dir) {
            return (dir == 1 && cell.hasHorz(netKind)) || (dir == 2 && cell.hasVert(netKind));
        };
        struct PortCandidate {
            Port src;
            Port dst;
            int srcIdx;
            int dstIdx;
            float score;
        };

        std::vector<PortCandidate> candidates;
        candidates.reserve(srcOuts.size() * dstIns.size());

        for (size_t i = 0; i < srcOuts.size(); i++) {
            const auto po = srcOuts[i];
            if (po.kind != netKind) continue;
            if (!enableDynamicPorts && net.srcPortIdx != -1 && net.srcPortIdx != (int)i) continue;
            auto itSrc = srcPortItem.find({net.srcId, (int)i});
            if (itSrc != srcPortItem.end() && itSrc->second != net.itemId) continue;
            if (usedPorts.count(PortUseKey{net.srcId, (int)i, true})) continue;

            for (size_t j = 0; j < dstIns.size(); j++) {
                const auto pi = dstIns[j];
                if (pi.kind != netKind) continue;
                if (!enableDynamicPorts && net.dstPortIdx != -1 && net.dstPortIdx != (int)j) continue;
                auto itDst = dstPortItem.find({net.dstId, (int)j});
                if (itDst != dstPortItem.end() && itDst->second != net.itemId) continue;
                if (usedPorts.count(PortUseKey{net.dstId, (int)j, false})) continue;

                float score = (float)(std::abs(po.x - pi.x) + std::abs(po.y - pi.y));
                if (net.srcPortIdx == (int)i) score -= 0.1f;
                if (net.dstPortIdx == (int)j) score -= 0.1f;

                const int startX = po.x + po.dx;
                const int startY = po.y + po.dy;
                const int endX = pi.x + pi.dx;
                const int endY = pi.y + pi.dy;
                const bool endpointOutOfBounds =
                    startX < 0 || startY < 0 || startX >= maxW || startY >= maxH ||
                    endX < 0 || endY < 0 || endX >= maxW || endY >= maxH;
                if (endpointOutOfBounds) score += 1000.0f;

                candidates.push_back({po, pi, (int)i, (int)j, score});
            }
        }
        if (candidates.empty()) continue;

        std::sort(candidates.begin(), candidates.end(), [](const PortCandidate& a, const PortCandidate& b) {
            if (a.score == b.score) {
                if (a.srcIdx == b.srcIdx) return a.dstIdx < b.dstIdx;
                return a.srcIdx < b.srcIdx;
            }
            return a.score < b.score;
        });

        auto& currentRoute = results[netIdx];
        currentRoute.success = false;
        currentRoute.transport = netKind;
        const size_t maxPortAttempts = std::min<size_t>(12, candidates.size());
        bool routed = false;

        for (size_t attempt = 0; attempt < maxPortAttempts; ++attempt) {
            const auto& candidate = candidates[attempt];
            const Port bestSrc = candidate.src;
            const Port bestDst = candidate.dst;
            const int bestSrcIdx = candidate.srcIdx;
            const int bestDstIdx = candidate.dstIdx;

            currentRoute.srcPortIdx = bestSrcIdx;
            currentRoute.dstPortIdx = bestDstIdx;

            auto reserveSelectedPorts = [&]() {
                usedPorts.insert(PortUseKey{net.srcId, bestSrcIdx, true});
                usedPorts.insert(PortUseKey{net.dstId, bestDstIdx, false});
            };

            const RouteCacheKey key{netIdx, src->x, src->y, src->rotation,
                                    dst->x, dst->y, dst->rotation,
                                    bestSrcIdx, bestDstIdx, maxW, maxH,
                                    static_cast<uint8_t>(netKind)};

            if (cache != nullptr) {
                auto cachedResult = cache->get(key);
                if (cachedResult.has_value()) {
                    if (!cachedResult.value().success) {
                        continue;
                    }

                    bool pathSafe = true;
                    const auto& path = cachedResult.value().path;
                    for (size_t pathIdx = 1; pathIdx + 1 < path.size(); ++pathIdx) {
                        const auto& point = path[pathIdx];
                        const auto& prev = path[pathIdx - 1];
                        const auto& next = path[pathIdx + 1];
                        const int dir = (point.x != prev.x) ? 1 : 2;
                        const int outDir = (next.x != point.x) ? 1 : 2;
                        if (point.x < 0 || point.x >= maxW || point.y < 0 || point.y >= maxH) {
                            pathSafe = false;
                            break;
                        }
                        const auto& cell = gridMap[cellIdx(point.x, point.y)];
                        if (cell.hasBuilding(netKind)) {
                            pathSafe = false;
                            break;
                        }
                        if (cell.hasTurn(netKind)) {
                            pathSafe = false;
                            break;
                        }
                        if (dir != outDir && (cell.hasHorz(netKind) || cell.hasVert(netKind))) {
                            pathSafe = false;
                            break;
                        }
                        if ((dir == 1 && cell.hasHorz(netKind)) || (dir == 2 && cell.hasVert(netKind))) {
                            pathSafe = false;
                            break;
                        }
                    }

                    if (pathSafe) {
                        auto& rNet = results[netIdx];
                        rNet = cachedResult.value();
                        rNet.netIdx = netIdx;
                        rNet.srcPortIdx = bestSrcIdx;
                        rNet.dstPortIdx = bestDstIdx;
                        rNet.transport = netKind;

                        if (rNet.path.size() > 2) {
                            int intersections = 0;
                            for (size_t pathCellIdx = 1; pathCellIdx < rNet.path.size() - 1; pathCellIdx++) {
                                int curX = rNet.path[pathCellIdx].x;
                                int curY = rNet.path[pathCellIdx].y;
                                int pX = rNet.path[pathCellIdx - 1].x;
                                int nX = rNet.path[pathCellIdx + 1].x;
                                int dir = (curX != pX) ? 1 : 2;
                                int outDir = (nX != curX) ? 1 : 2;
                                auto& cell = gridMap[cellIdx(curX, curY)];
                                if (dir == 1) {
                                    if (cell.hasVert(netKind)) intersections++;
                                    cell.setHorz(netKind);
                                }
                                if (dir == 2) {
                                    if (cell.hasHorz(netKind)) intersections++;
                                    cell.setVert(netKind);
                                }
                                if (dir != outDir) {
                                    cell.setTurn(netKind);
                                }
                            }
                            rNet.intersections = intersections;
                        }

                        reserveSelectedPorts();
                        routed = true;
                        break;
                    }
                }
            }

            if (bestSrc.x < 0 || bestSrc.y < 0 || bestDst.x < 0 || bestDst.y < 0 ||
                bestSrc.x >= maxW || bestSrc.y >= maxH || bestDst.x >= maxW || bestDst.y >= maxH) {
                continue;
            }

            auto commitDirectAttachmentRoute = [&](RoutedNet& routeOut) {
                routeOut.success = true;
                routeOut.transport = netKind;
                routeOut.path.clear();
                routeOut.path.push_back(bestSrc);
                routeOut.path.push_back(bestDst);
                routeOut.length = (int)routeOut.path.size();
                routeOut.bends = 0;
                routeOut.intersections = 0;
                reserveSelectedPorts();
            };

            if (bestSrc.x + bestSrc.dx == bestDst.x && bestSrc.y + bestSrc.dy == bestDst.y) {
                if (allowsDirectIOAttachment(src->typeId, dst->typeId)) {
                    commitDirectAttachmentRoute(results[netIdx]);
                    if (cache != nullptr) cache->put(key, results[netIdx]);
                    routed = true;
                    break;
                }
                continue;
            }

            int startX = bestSrc.x + bestSrc.dx;
            int startY = bestSrc.y + bestSrc.dy;
            int endX = bestDst.x + bestDst.dx;
            int endY = bestDst.y + bestDst.dy;

            if ((startX == bestDst.x && startY == bestDst.y) || (endX == bestSrc.x && endY == bestSrc.y)) {
                if (allowsDirectIOAttachment(src->typeId, dst->typeId)) {
                    commitDirectAttachmentRoute(results[netIdx]);
                    if (cache != nullptr) cache->put(key, results[netIdx]);
                    routed = true;
                    break;
                }
                continue;
            }

            if (startX < 0 || startY < 0 || startX >= maxW || startY >= maxH) continue;
            if (endX < 0 || endY < 0 || endX >= maxW || endY >= maxH) continue;
            if (gridMap[cellIdx(startX, startY)].hasBuilding(netKind) ||
                gridMap[cellIdx(endX, endY)].hasBuilding(netKind)) continue;
            if (gridMap[cellIdx(startX, startY)].hasTurn(netKind) ||
                gridMap[cellIdx(endX, endY)].hasTurn(netKind)) continue;

            const int startDir = (bestSrc.dx != 0) ? 1 : 2;
            const int requiredApproachDir = (bestDst.dx != 0) ? 1 : 2;
            if (hasSameAxisLine(gridMap[cellIdx(startX, startY)], startDir) ||
                hasSameAxisLine(gridMap[cellIdx(endX, endY)], requiredApproachDir)) {
                continue;
            }

            std::priority_queue<AState, std::vector<AState>, std::greater<AState>> open;
            std::vector<float> costSoFar(stateCount, std::numeric_limits<float>::infinity());
            std::vector<int> parentState(stateCount, -1);

            float minD = (float)(std::abs(startX - endX) + std::abs(startY - endY));
            open.push({startX, startY, startDir, 0.0f, minD});
            costSoFar[stateIdx(startX, startY, startDir)] = 0.0f;

            int dx[4] = {1, -1, 0, 0};
            int dy[4] = {0, 0, 1, -1};

            const auto& endCell = gridMap[cellIdx(endX, endY)];
            const bool endCellAllowsTurn = !endCell.hasHorz(netKind) && !endCell.hasVert(netKind);

            bool found = false;
            int bestEndState = -1;
            float bestGoalCost = std::numeric_limits<float>::infinity();

            while (!open.empty()) {
                AState current = open.top();
                open.pop();

                // Admissible lower bound: no remaining state can beat bestGoalCost.
                if (current.f >= bestGoalCost) {
                    break;
                }

                const int curState = stateIdx(current.x, current.y, current.dir);
                if (current.g > costSoFar[curState]) continue;

                // Keep no-immediate-backtrack semantics to prevent 180-degree U-turns.
                int px = bestSrc.x, py = bestSrc.y;
                int prevState = parentState[curState];
                if (prevState != -1) {
                    const int prevCell = prevState / 3;
                    px = prevCell % maxW;
                    py = prevCell / maxW;
                }

                if (current.x == endX && current.y == endY) {
                    const int inDx = current.x - px;
                    const int inDy = current.y - py;
                    const bool is180UTurn = (inDx == bestDst.dx && inDy == bestDst.dy);
                    if (!is180UTurn) {
                        if (current.dir == requiredApproachDir) {
                            if (current.g < bestGoalCost) {
                                bestGoalCost = current.g;
                                bestEndState = curState;
                                found = true;
                            }
                        } else if (endCellAllowsTurn) {
                            // Allow a clean 90-degree turn on empty (endX, endY) into bestDst.
                            const float turnGoalCost = current.g + bendWeight;
                            if (turnGoalCost < bestGoalCost) {
                                bestGoalCost = turnGoalCost;
                                bestEndState = curState;
                                found = true;
                            }
                        }
                    }
                    if (current.dir == requiredApproachDir) {
                        continue;
                    }
                }

                for (int dirIdx = 0; dirIdx < 4; dirIdx++) {
                    int nx = current.x + dx[dirIdx];
                    int ny = current.y + dy[dirIdx];

                    if (nx == px && ny == py) continue;
                    if (nx < 0 || nx >= maxW || ny < 0 || ny >= maxH) continue;

                    int nextDir = (dx[dirIdx] != 0) ? 1 : 2;
                    if (current.dir != 0 && current.dir != nextDir) {
                        const auto& currentCell = gridMap[cellIdx(current.x, current.y)];
                        if (currentCell.hasHorz(netKind) || currentCell.hasVert(netKind)) continue;
                    }
                    const auto& nextCell = gridMap[cellIdx(nx, ny)];
                    if (nextCell.hasBuilding(netKind)) continue;
                    if (nextCell.hasTurn(netKind)) continue;
                    if (hasSameAxisLine(nextCell, nextDir)) continue;

                    float addedCost = 1.0f;
                    if (current.dir != 0 && current.dir != nextDir) addedCost += bendWeight;

                    float newCost = current.g + addedCost;
                    const int nextState = stateIdx(nx, ny, nextDir);
                    if (newCost < costSoFar[nextState]) {
                        costSoFar[nextState] = newCost;
                        float h = (float)(std::abs(nx - endX) + std::abs(ny - endY));
                        open.push({nx, ny, nextDir, newCost, newCost + h});
                        parentState[nextState] = curState;
                    }
                }
            }

            auto& rNet = results[netIdx];
            rNet.success = found;
            rNet.transport = netKind;
            if (!found) {
                continue;
            }

            std::vector<Port> path;
            int curr = bestEndState;

            path.push_back(bestDst);
            while (curr != -1) {
                const int cell = curr / 3;
                const int cx = cell % maxW;
                const int cy = cell / maxW;
                if (cx == startX && cy == startY) break;
                path.push_back({cx, cy, 0, 0, netKind});
                curr = parentState[curr];
            }
            path.push_back({startX, startY, 0, 0, netKind});
            path.push_back(bestSrc);
            std::reverse(path.begin(), path.end());
            rNet.path = path;
            rNet.length = (int)path.size();

            int bends = 0;
            if (path.size() >= 3) {
                for (size_t pathIdx = 1; pathIdx < path.size() - 1; pathIdx++) {
                    int px = path[pathIdx - 1].x;
                    int py = path[pathIdx - 1].y;
                    int cx = path[pathIdx].x;
                    int cy = path[pathIdx].y;
                    int nx = path[pathIdx + 1].x;
                    int ny = path[pathIdx + 1].y;
                    if ((cx - px) * (ny - cy) - (cy - py) * (nx - cx) != 0) {
                        bends++;
                    }
                }
            }
            rNet.bends = bends;

            DEBUG_LOG("ROUTER", "Net " << netIdx << " (" << transportKindToString(netKind) << ") SUCCESS | Src("
                      << bestSrc.x << "," << bestSrc.y << ") -> Dst(" << bestDst.x << "," << bestDst.y
                      << ") | Length: " << rNet.length << " | Bends: " << bends);

            if (cache != nullptr) {
                cache->put(key, rNet);
            }

            int intersections = 0;
            for (size_t pathIdx = 1; pathIdx < path.size() - 1; pathIdx++) {
                int curX = path[pathIdx].x;
                int curY = path[pathIdx].y;
                int pX = path[pathIdx - 1].x;
                int nX = path[pathIdx + 1].x;
                int dir = (curX != pX) ? 1 : 2;
                int outDir = (nX != curX) ? 1 : 2;
                auto& cell = gridMap[cellIdx(curX, curY)];
                if (dir == 1) {
                    if (cell.hasVert(netKind)) intersections++;
                    cell.setHorz(netKind);
                }
                if (dir == 2) {
                    if (cell.hasHorz(netKind)) intersections++;
                    cell.setVert(netKind);
                }
                if (dir != outDir) {
                    cell.setTurn(netKind);
                }
            }
            rNet.intersections = intersections;
            reserveSelectedPorts();
            routed = true;
            break;
        }

        if (!routed) {
            const auto& firstCandidate = candidates.front();
            currentRoute.srcPortIdx = firstCandidate.srcIdx;
            currentRoute.dstPortIdx = firstCandidate.dstIdx;
            DEBUG_LOG("ROUTER", "Net " << netIdx << " (" << transportKindToString(netKind)
                      << ") FAILED | No path found after " << maxPortAttempts << " candidate port attempts");
        }
    }

    // Summary
    int successful = 0, failed = 0;
    for (const auto& r : results) {
        if (r.success) successful++;
        else failed++;
    }
    DEBUG_LOG("ROUTER", "Routing complete | Success: " << successful << " | Failed: " << failed
              << " | Total: " << nets.size());

    return results;
}
