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
    int dir; // 0=East(+1,0), 1=West(-1,0), 2=South(0,+1), 3=North(0,-1)
    float g, f;
    bool operator>(const AState& o) const { return f > o.f; }
};

namespace {
constexpr int kDirDx[4] = {1, -1, 0, 0};
constexpr int kDirDy[4] = {0, 0, 1, -1};

inline int dirFromDelta(int dx, int dy) noexcept {
    if (dx > 0) return 0;
    if (dx < 0) return 1;
    if (dy > 0) return 2;
    return 3;
}

inline int axisOfDir(int dir) noexcept {
    return dir >> 1; // 0 = Horz, 1 = Vert
}

inline int oppositeDir(int dir) noexcept {
    return dir ^ 1;
}

inline bool hasSameAxisLine(const CellState& cell, TransportKind kind, int dir) noexcept {
    return (axisOfDir(dir) == 0) ? cell.hasHorz(kind) : cell.hasVert(kind);
}

inline int commitPathToGrid(std::vector<CellState>& gridMap,
                            int gridW,
                            const std::vector<Port>& path,
                            TransportKind kind) noexcept {
    if (path.size() <= 2) return 0;
    int intersections = 0;
    for (size_t pathIdx = 1; pathIdx + 1 < path.size(); ++pathIdx) {
        const int curX = path[pathIdx].x;
        const int curY = path[pathIdx].y;
        const int pX = path[pathIdx - 1].x;
        const int nX = path[pathIdx + 1].x;
        const int inAxis = (curX != pX) ? 0 : 1;
        const int outAxis = (nX != curX) ? 0 : 1;
        auto& cell = gridMap[curY * gridW + curX];
        if (inAxis != outAxis) {
            cell.setHorz(kind);
            cell.setVert(kind);
            cell.setTurn(kind);
        } else if (inAxis == 0) {
            if (cell.hasVert(kind)) intersections++;
            cell.setHorz(kind);
        } else {
            if (cell.hasHorz(kind)) intersections++;
            cell.setVert(kind);
        }
    }
    return intersections;
}

struct PairHash {
    std::size_t operator()(const std::pair<int, int>& p) const noexcept {
        std::size_t h1 = std::hash<int>{}(p.first);
        std::size_t h2 = std::hash<int>{}(p.second);
        return h1 ^ (h2 + 0x9e3779b97f4a7c15ULL + (h1 << 6) + (h1 >> 2));
    }
};

struct PortUseKey {
    int nodeId;
    int portIdx;
    bool isOutput;

    bool operator==(const PortUseKey& other) const noexcept {
        return nodeId == other.nodeId && portIdx == other.portIdx && isOutput == other.isOutput;
    }
};

struct PortUseKeyHash {
    std::size_t operator()(const PortUseKey& k) const noexcept {
        std::size_t h1 = std::hash<int>{}(k.nodeId);
        std::size_t h2 = std::hash<int>{}(k.portIdx);
        std::size_t h3 = std::hash<bool>{}(k.isOutput);
        return h1 ^ (h2 << 1) ^ (h3 << 2);
    }
};
} // namespace

std::vector<RoutedNet> Router::routeAll(const std::vector<FacilityNode>& nodes,
                                        const std::vector<LogicNet>& nets,
                                        int gridW, int gridH,
                                        float bendWeight,
                                        bool enableDynamicPorts,
                                        RouteCache* cache) {
    DEBUG_LOG("ROUTER", "Starting routing for " << nets.size() << " nets on " << gridW << "x" << gridH << " grid");

    const int maxW = gridW;
    const int maxH = gridH;
    const int stateCount = maxW * maxH * 4;
    const int bendWeightFixed = static_cast<int>(std::lround(bendWeight * 100.0f));

    auto cellIdx = [maxW](int x, int y) { return y * maxW + x; };
    auto stateIdx = [maxW](int x, int y, int dir) { return ((y * maxW + x) << 2) | dir; };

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
        auto itAS = nodeById.find(nets[a].srcId);
        auto itAD = nodeById.find(nets[a].dstId);
        auto itBS = nodeById.find(nets[b].srcId);
        auto itBD = nodeById.find(nets[b].dstId);
        const FacilityNode* aSrc = (itAS != nodeById.end()) ? itAS->second : nullptr;
        const FacilityNode* aDst = (itAD != nodeById.end()) ? itAD->second : nullptr;
        const FacilityNode* bSrc = (itBS != nodeById.end()) ? itBS->second : nullptr;
        const FacilityNode* bDst = (itBD != nodeById.end()) ? itBD->second : nullptr;
        float distA = (aSrc && aDst) ? std::abs(aSrc->centerX() - aDst->centerX()) + std::abs(aSrc->centerY() - aDst->centerY()) : 0.0f;
        float distB = (bSrc && bDst) ? std::abs(bSrc->centerX() - bDst->centerX()) + std::abs(bSrc->centerY() - bDst->centerY()) : 0.0f;
        if (distA == distB) return a < b;
        return distA < distB; // Shortest manhattan distance first, deterministic tie-break
    });

    for (size_t i = 0; i < nets.size(); i++) {
        results[i].netIdx = (int)i;
        results[i].success = false;
        results[i].transport = nets[i].transport;
    }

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
        auto itSrcNode = nodeById.find(net.srcId);
        auto itDstNode = nodeById.find(net.dstId);
        if (itSrcNode == nodeById.end() || itDstNode == nodeById.end()) continue;
        const FacilityNode* src = itSrcNode->second;
        const FacilityNode* dst = itDstNode->second;

        const auto& srcOuts = src->getWorldOutputs();
        const auto& dstIns = dst->getWorldInputs();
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
                                    static_cast<uint8_t>(netKind), bendWeightFixed};

            if (cache != nullptr) {
                auto cachedResult = cache->get(key);
                if (cachedResult.has_value()) {
                    if (!cachedResult.value().success) {
                        continue;
                    }

                    bool pathSafe = true;
                    const auto& path = cachedResult.value().path;
                    if (path.size() < 2 || !(path.front() == bestSrc) || !(path.back() == bestDst)) {
                        pathSafe = false;
                    } else if (path.size() == 2 && !allowsDirectIOAttachment(src->typeId, dst->typeId)) {
                        pathSafe = false;
                    }
                    for (size_t pathIdx = 1; pathSafe && pathIdx + 1 < path.size(); ++pathIdx) {
                        const auto& point = path[pathIdx];
                        const auto& prev = path[pathIdx - 1];
                        const auto& next = path[pathIdx + 1];
                        const int inAxis = (point.x != prev.x) ? 0 : 1;
                        const int outAxis = (next.x != point.x) ? 0 : 1;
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
                        if (inAxis != outAxis && (cell.hasHorz(netKind) || cell.hasVert(netKind))) {
                            pathSafe = false;
                            break;
                        }
                        if ((inAxis == 0 && cell.hasHorz(netKind)) || (inAxis == 1 && cell.hasVert(netKind))) {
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
                        rNet.intersections = commitPathToGrid(gridMap, maxW, rNet.path, netKind);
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

            const int startDir = dirFromDelta(bestSrc.dx, bestSrc.dy);
            const int enterDstDir = dirFromDelta(-bestDst.dx, -bestDst.dy);
            if (hasSameAxisLine(gridMap[cellIdx(startX, startY)], netKind, startDir) ||
                hasSameAxisLine(gridMap[cellIdx(endX, endY)], netKind, enterDstDir)) {
                continue;
            }

            std::priority_queue<AState, std::vector<AState>, std::greater<AState>> open;
            std::vector<float> costSoFar(stateCount, std::numeric_limits<float>::infinity());
            std::vector<int> parentState(stateCount, -1);

            const float minD = static_cast<float>(std::abs(startX - endX) + std::abs(startY - endY));
            const int startState = stateIdx(startX, startY, startDir);
            open.push({startX, startY, startDir, 0.0f, minD});
            costSoFar[startState] = 0.0f;
            parentState[startState] = -2; // Root sentinel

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

                if (current.x == endX && current.y == endY) {
                    if (current.dir == enterDstDir) {
                        if (current.g < bestGoalCost) {
                            bestGoalCost = current.g;
                            bestEndState = curState;
                            found = true;
                        }
                    } else if (current.dir != oppositeDir(enterDstDir) && endCellAllowsTurn) {
                        // Allow a clean 90-degree turn on empty (endX, endY) into bestDst.
                        const float turnGoalCost = current.g + bendWeight;
                        if (turnGoalCost < bestGoalCost) {
                            bestGoalCost = turnGoalCost;
                            bestEndState = curState;
                            found = true;
                        }
                    }
                    // Never expand out of the single target cell: any return would self-collide on endCell.
                    continue;
                }

                const auto& currentCell = gridMap[cellIdx(current.x, current.y)];
                const bool canTurnHere = !currentCell.hasHorz(netKind) && !currentCell.hasVert(netKind);

                for (int nextDir = 0; nextDir < 4; ++nextDir) {
                    if (nextDir == oppositeDir(current.dir)) continue; // No 180-degree U-turn

                    const int nx = current.x + kDirDx[nextDir];
                    const int ny = current.y + kDirDy[nextDir];
                    if (nx < 0 || nx >= maxW || ny < 0 || ny >= maxH) continue;

                    const bool isTurn = (nextDir != current.dir);
                    if (isTurn && !canTurnHere) continue;

                    const auto& nextCell = gridMap[cellIdx(nx, ny)];
                    if (nextCell.hasBuilding(netKind)) continue;
                    if (nextCell.hasTurn(netKind)) continue;
                    if (hasSameAxisLine(nextCell, netKind, nextDir)) continue;

                    const float addedCost = isTurn ? (1.0f + bendWeight) : 1.0f;
                    const float newCost = current.g + addedCost;
                    const int nextState = stateIdx(nx, ny, nextDir);
                    if (newCost < costSoFar[nextState]) {
                        costSoFar[nextState] = newCost;
                        const float h = static_cast<float>(std::abs(nx - endX) + std::abs(ny - endY));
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
            while (curr >= 0) {
                const int cell = curr >> 2;
                const int cx = cell % maxW;
                const int cy = cell / maxW;
                path.push_back({cx, cy, 0, 0, netKind});
                curr = parentState[curr];
            }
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

            rNet.intersections = commitPathToGrid(gridMap, maxW, path, netKind);
            if (cache != nullptr) {
                cache->put(key, rNet);
            }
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

RouteVerificationResult Router::verifyRouting(const std::vector<FacilityNode>& nodes,
                                              const std::vector<LogicNet>& nets,
                                              const std::vector<RoutedNet>& routes,
                                              int gridW, int gridH,
                                              bool enableDynamicPorts) {
    RouteVerificationResult res;
    auto fail = [&res](const std::string& msg) {
        res.valid = false;
        res.error = msg;
        return res;
    };

    if (gridW <= 0 || gridH <= 0) {
        return fail("Invalid grid dimensions");
    }
    if (routes.size() != nets.size()) {
        return fail("Route count does not match net count");
    }

    std::vector<CellState> gridMap(static_cast<size_t>(gridW) * gridH);
    std::unordered_map<int, const FacilityNode*> nodeById;
    nodeById.reserve(nodes.size());
    for (const auto& n : nodes) {
        nodeById[n.id] = &n;
        const bool blocksBelt = !isBeltBridgeType(n.typeId);
        const bool blocksPipe = !isPipeBridgeType(n.typeId);
        if (blocksBelt || blocksPipe) {
            for (int y = n.y; y < n.y + n.getH(); ++y) {
                for (int x = n.x; x < n.x + n.getW(); ++x) {
                    if (y >= 0 && y < gridH && x >= 0 && x < gridW) {
                        auto& cell = gridMap[static_cast<size_t>(y) * gridW + x];
                        if (blocksBelt) cell.setBeltBuilding();
                        if (blocksPipe) cell.setPipeBuilding();
                    }
                }
            }
        }
    }

    std::unordered_map<std::pair<int, int>, std::string, PairHash> srcPortItem;
    std::unordered_map<std::pair<int, int>, std::string, PairHash> dstPortItem;
    for (const auto& n : nets) {
        if (n.srcPortIdx != -1) srcPortItem[{n.srcId, n.srcPortIdx}] = n.itemId;
        if (n.dstPortIdx != -1) dstPortItem[{n.dstId, n.dstPortIdx}] = n.itemId;
    }

    std::unordered_set<PortUseKey, PortUseKeyHash> usedPorts;
    usedPorts.reserve(nets.size() * 4 + 1);

    int reportedIntersections = 0;

    for (size_t i = 0; i < nets.size(); ++i) {
        const auto& net = nets[i];
        const auto& r = routes[i];
        if (r.netIdx != static_cast<int>(i)) {
            return fail("Route netIdx mismatch at index " + std::to_string(i));
        }
        if (r.transport != net.transport) {
            return fail("Route transport mismatch at net " + std::to_string(i));
        }
        if (!r.success) continue;

        auto itSrc = nodeById.find(net.srcId);
        auto itDst = nodeById.find(net.dstId);
        if (itSrc == nodeById.end() || itDst == nodeById.end()) {
            return fail("Route references missing node at net " + std::to_string(i));
        }
        const FacilityNode* src = itSrc->second;
        const FacilityNode* dst = itDst->second;
        const auto& srcOuts = src->getWorldOutputs();
        const auto& dstIns = dst->getWorldInputs();

        if (r.srcPortIdx < 0 || r.srcPortIdx >= static_cast<int>(srcOuts.size()) ||
            r.dstPortIdx < 0 || r.dstPortIdx >= static_cast<int>(dstIns.size())) {
            return fail("Out-of-range port index at net " + std::to_string(i));
        }
        if (!enableDynamicPorts) {
            if (net.srcPortIdx != -1 && r.srcPortIdx != net.srcPortIdx) {
                return fail("Dynamic src port used when disabled at net " + std::to_string(i));
            }
            if (net.dstPortIdx != -1 && r.dstPortIdx != net.dstPortIdx) {
                return fail("Dynamic dst port used when disabled at net " + std::to_string(i));
            }
        }

        const Port& po = srcOuts[r.srcPortIdx];
        const Port& pi = dstIns[r.dstPortIdx];
        if (po.kind != net.transport || pi.kind != net.transport) {
            return fail("Port transport kind mismatch at net " + std::to_string(i));
        }
        auto itSrcItem = srcPortItem.find({net.srcId, r.srcPortIdx});
        if (itSrcItem != srcPortItem.end() && itSrcItem->second != net.itemId) {
            return fail("Source port item mismatch at net " + std::to_string(i));
        }
        auto itDstItem = dstPortItem.find({net.dstId, r.dstPortIdx});
        if (itDstItem != dstPortItem.end() && itDstItem->second != net.itemId) {
            return fail("Destination port item mismatch at net " + std::to_string(i));
        }
        if (!usedPorts.insert(PortUseKey{net.srcId, r.srcPortIdx, true}).second) {
            return fail("Duplicate source port usage at net " + std::to_string(i));
        }
        if (!usedPorts.insert(PortUseKey{net.dstId, r.dstPortIdx, false}).second) {
            return fail("Duplicate destination port usage at net " + std::to_string(i));
        }

        if (r.path.size() < 2 || static_cast<int>(r.path.size()) != r.length) {
            return fail("Invalid path length metadata at net " + std::to_string(i));
        }
        if (!(r.path.front() == po) || !(r.path.back() == pi)) {
            return fail("Path endpoints do not match selected ports at net " + std::to_string(i));
        }
        if (po.x < 0 || po.x >= gridW || po.y < 0 || po.y >= gridH ||
            pi.x < 0 || pi.x >= gridW || pi.y < 0 || pi.y >= gridH) {
            return fail("Endpoint port out of grid bounds at net " + std::to_string(i));
        }

        if (r.path.size() == 2) {
            const bool adj = (po.x + po.dx == pi.x && po.y + po.dy == pi.y) ||
                             (pi.x + pi.dx == po.x && pi.y + pi.dy == po.y);
            if (!adj || !allowsDirectIOAttachment(src->typeId, dst->typeId)) {
                return fail("Illegal direct IO attachment at net " + std::to_string(i));
            }
            if (r.bends != 0 || r.intersections != 0) {
                return fail("Non-zero bends/intersections on direct attachment at net " + std::to_string(i));
            }
            res.verifiedSuccessCount++;
            continue;
        }

        // Verify start exit and end entry cells match port normals.
        const int startX = po.x + po.dx;
        const int startY = po.y + po.dy;
        const int endX = pi.x + pi.dx;
        const int endY = pi.y + pi.dy;
        if (r.path[1].x != startX || r.path[1].y != startY) {
            return fail("Path first cell does not match src port exit at net " + std::to_string(i));
        }
        if (r.path[r.path.size() - 2].x != endX || r.path[r.path.size() - 2].y != endY) {
            return fail("Path last cell does not match dst port entry at net " + std::to_string(i));
        }

        int bends = 0;
        for (size_t p = 1; p + 1 < r.path.size(); ++p) {
            const auto& prev = r.path[p - 1];
            const auto& cur = r.path[p];
            const auto& next = r.path[p + 1];

            if (cur.x < 0 || cur.x >= gridW || cur.y < 0 || cur.y >= gridH) {
                return fail("Path cell out of bounds at net " + std::to_string(i));
            }
            const int inDx = cur.x - prev.x;
            const int inDy = cur.y - prev.y;
            const int outDx = next.x - cur.x;
            const int outDy = next.y - cur.y;
            if (std::abs(inDx) + std::abs(inDy) != 1 || std::abs(outDx) + std::abs(outDy) != 1) {
                return fail("Non-orthogonal or non-unit step at net " + std::to_string(i));
            }
            if (inDx + outDx == 0 && inDy + outDy == 0) {
                return fail("180-degree U-turn detected at net " + std::to_string(i));
            }

            const int inAxis = (inDx != 0) ? 0 : 1;
            const int outAxis = (outDx != 0) ? 0 : 1;
            const bool isTurn = (inAxis != outAxis);
            if (isTurn) bends++;

            auto& cell = gridMap[static_cast<size_t>(cur.y) * gridW + cur.x];
            if (cell.hasBuilding(net.transport)) {
                return fail("Path collides with building at net " + std::to_string(i));
            }
            if (cell.hasTurn(net.transport)) {
                return fail("Path collides with existing turn cell at net " + std::to_string(i));
            }
            if (isTurn) {
                if (cell.hasHorz(net.transport) || cell.hasVert(net.transport)) {
                    return fail("Turn placed on occupied belt/pipe cell at net " + std::to_string(i));
                }
                cell.setHorz(net.transport);
                cell.setVert(net.transport);
                cell.setTurn(net.transport);
            } else if (inAxis == 0) {
                if (cell.hasHorz(net.transport)) {
                    return fail("Parallel horizontal collision at net " + std::to_string(i));
                }
                cell.setHorz(net.transport);
            } else {
                if (cell.hasVert(net.transport)) {
                    return fail("Parallel vertical collision at net " + std::to_string(i));
                }
                cell.setVert(net.transport);
            }
        }

        if (bends != r.bends) {
            return fail("Bend count metadata mismatch at net " + std::to_string(i));
        }

        res.verifiedSuccessCount++;
        res.verifiedBends += bends;
        reportedIntersections += r.intersections;
    }

    // Count exact total orthogonal crossings on both layers.
    int actualIntersections = 0;
    for (const auto& cell : gridMap) {
        if (cell.hasHorz(TransportKind::Conveyor) && cell.hasVert(TransportKind::Conveyor) &&
            !cell.hasTurn(TransportKind::Conveyor)) {
            actualIntersections++;
        }
        if (cell.hasHorz(TransportKind::Pipe) && cell.hasVert(TransportKind::Pipe) &&
            !cell.hasTurn(TransportKind::Pipe)) {
            actualIntersections++;
        }
    }
    res.verifiedIntersections = actualIntersections;
    if (reportedIntersections != actualIntersections) {
        return fail("Total intersection count mismatch (reported=" + std::to_string(reportedIntersections) +
                    ", actual=" + std::to_string(actualIntersections) + ")");
    }

    return res;
}
