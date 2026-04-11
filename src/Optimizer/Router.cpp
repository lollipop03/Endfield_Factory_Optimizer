/** @file Router.cpp - A* pathfinding for orthogonal conveyor belts. */
#include "Router.h"
#include "../Core/Debug.h"
#include <queue>
#include <algorithm>
#include <cmath>
#include <numeric>
#include <unordered_map>
#include <unordered_set>
#include <limits>

struct CellState {
    uint8_t flags = 0;
    static constexpr uint8_t BUILDING = 1u << 0;
    static constexpr uint8_t HORZ_BELT = 1u << 1;
    static constexpr uint8_t VERT_BELT = 1u << 2;

    bool hasBuilding() const { return (flags & BUILDING) != 0; }
    bool hasHorzBelt() const { return (flags & HORZ_BELT) != 0; }
    bool hasVertBelt() const { return (flags & VERT_BELT) != 0; }
    void setBuilding() { flags |= BUILDING; }
    void setHorzBelt() { flags |= HORZ_BELT; }
    void setVertBelt() { flags |= VERT_BELT; }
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
        if (!isBridgeType(n.typeId)) {
            for (int y = n.y; y < n.y + n.getH(); y++) {
                for (int x = n.x; x < n.x + n.getW(); x++) {
                    if (y >= 0 && y < maxH && x >= 0 && x < maxW) {
                        gridMap[cellIdx(x, y)].setBuilding();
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
    }

    // Helper to hash std::pair<int, int> for unordered containers
    struct PairHash {
        std::size_t operator()(const std::pair<int, int>& p) const {
            // Use standard hash combination technique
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
        const FacilityNode* src = nodeById[net.srcId];
        const FacilityNode* dst = nodeById[net.dstId];
        if (!src || !dst) continue;

        auto srcOuts = src->getWorldOutputs();
        auto dstIns = dst->getWorldInputs();
        auto hasSameAxisBelt = [](const CellState& cell, int dir) {
            return (dir == 1 && cell.hasHorzBelt()) || (dir == 2 && cell.hasVertBelt());
        };

        Port bestSrc = {0,0};
        Port bestDst = {0,0};
        int bestSrcIdx = -1;
        int bestDstIdx = -1;
        float minDist = std::numeric_limits<float>::infinity();

        for (size_t i = 0; i < srcOuts.size(); i++) {
            if (!enableDynamicPorts && net.srcPortIdx != -1 && net.srcPortIdx != (int)i) continue;
            auto itSrc = srcPortItem.find({net.srcId, (int)i});
            if (itSrc != srcPortItem.end() && itSrc->second != net.itemId) continue;

            auto po = srcOuts[i];
            if (usedPorts.count(PortUseKey{net.srcId, (int)i, true})) continue;

            for (size_t j = 0; j < dstIns.size(); j++) {
                if (!enableDynamicPorts && net.dstPortIdx != -1 && net.dstPortIdx != (int)j) continue;
                auto itDst = dstPortItem.find({net.dstId, (int)j});
                if (itDst != dstPortItem.end() && itDst->second != net.itemId) continue;

                auto pi = dstIns[j];
                if (usedPorts.count(PortUseKey{net.dstId, (int)j, false})) continue;

                float d = (float)(std::abs(po.x - pi.x) + std::abs(po.y - pi.y));
                if (net.srcPortIdx == (int)i) d -= 0.1f;
                if (net.dstPortIdx == (int)j) d -= 0.1f;

                if (d < minDist) { 
                    minDist = d; 
                    bestSrc = po; 
                    bestDst = pi; 
                    bestSrcIdx = (int)i;
                    bestDstIdx = (int)j;
                }
            }
        }
        if (!std::isfinite(minDist)) continue; 
        
        auto& currentRoute = results[netIdx];
        currentRoute.srcPortIdx = bestSrcIdx;
        currentRoute.dstPortIdx = bestDstIdx;
        
        usedPorts.insert(PortUseKey{net.srcId, bestSrcIdx, true});
        usedPorts.insert(PortUseKey{net.dstId, bestDstIdx, false});

        // Check cache if available
        if (cache != nullptr) {
            RouteCacheKey key{netIdx, src->x, src->y, src->rotation,
                             dst->x, dst->y, dst->rotation,
                             bestSrcIdx, bestDstIdx, maxW, maxH};
            auto cachedResult = cache->get(key);
            if (cachedResult.has_value()) {
                bool pathSafe = true;
                if (cachedResult.value().success) {
                    const auto& path = cachedResult.value().path;
                    for (size_t pathIdx = 1; pathIdx + 1 < path.size(); ++pathIdx) {
                        const auto& point = path[pathIdx];
                        const auto& prev = path[pathIdx - 1];
                        const int dir = (point.x != prev.x) ? 1 : 2;
                        if (point.x < 0 || point.x >= maxW || point.y < 0 || point.y >= maxH) {
                            pathSafe = false;
                            break;
                        }
                        const auto& cell = gridMap[cellIdx(point.x, point.y)];
                        if (cell.hasBuilding()) {
                            pathSafe = false;
                            break;
                        }
                        if ((dir == 1 && cell.hasHorzBelt()) || (dir == 2 && cell.hasVertBelt())) {
                            pathSafe = false;
                            break;
                        }
                    }
                }

                if (pathSafe) {
                    // Cache hit - use cached route over validated free space
                    auto& rNet = results[netIdx];
                    rNet = cachedResult.value();
                    rNet.netIdx = netIdx; // Ensure netIdx is correct
                    rNet.srcPortIdx = bestSrcIdx;
                    rNet.dstPortIdx = bestDstIdx;
                    
                    // Update grid map with cached path
                    if (rNet.success && rNet.path.size() > 2) {
                        int intersections = 0;
                        for (size_t i = 1; i < rNet.path.size() - 1; i++) {
                            int curX = rNet.path[i].x;
                            int curY = rNet.path[i].y;
                            int pX = rNet.path[i - 1].x;
                            int dir = (curX != pX) ? 1 : 2;
                            auto& cell = gridMap[cellIdx(curX, curY)];
                            if (dir == 1) {
                                if (cell.hasVertBelt()) intersections++;
                                cell.setHorzBelt();
                            }
                            if (dir == 2) {
                                if (cell.hasHorzBelt()) intersections++;
                                cell.setVertBelt();
                            }
                        }
                        rNet.intersections = intersections;
                    }
                    continue; // Skip A* search
                }
            }
        }

        if (bestSrc.x < 0 || bestSrc.y < 0 || bestDst.x < 0 || bestDst.y < 0 ||
            bestSrc.x >= maxW || bestSrc.y >= maxH || bestDst.x >= maxW || bestDst.y >= maxH) continue;

        auto commitDirectAttachmentRoute = [&](RoutedNet& routeOut) {
            routeOut.success = true;
            routeOut.path.clear();
            routeOut.path.push_back(bestSrc);
            routeOut.path.push_back(bestDst);
            routeOut.length = (int)routeOut.path.size();
            routeOut.bends = 0;
            routeOut.intersections = 0;
        };

        if (bestSrc.x + bestSrc.dx == bestDst.x && bestSrc.y + bestSrc.dy == bestDst.y) {
            if (allowsDirectIOAttachment(src->typeId, dst->typeId)) {
                commitDirectAttachmentRoute(results[netIdx]);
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
            }
            continue; // Enforce minimal 1-block wide gap restriction between connections
        }

        if (startX < 0 || startY < 0 || startX >= maxW || startY >= maxH) continue;
        if (endX < 0 || endY < 0 || endX >= maxW || endY >= maxH) continue;
        if (gridMap[cellIdx(startX, startY)].hasBuilding() || gridMap[cellIdx(endX, endY)].hasBuilding()) continue;
        const int startDir = (bestSrc.dx != 0) ? 1 : 2;
        const int requiredApproachDir = (bestDst.dx != 0) ? 1 : 2;
        if (hasSameAxisBelt(gridMap[cellIdx(startX, startY)], startDir) ||
            hasSameAxisBelt(gridMap[cellIdx(endX, endY)], requiredApproachDir)) {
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
        
        bool found = false;
        int bestEndState = -1;

        while (!open.empty()) {
            AState current = open.top();
            open.pop();
            const int curState = stateIdx(current.x, current.y, current.dir);

            if (current.x == endX && current.y == endY) {
                if (current.dir == requiredApproachDir) {
                    found = true;
                    bestEndState = curState;
                    break;
                }
            }

            if (current.g > costSoFar[curState]) continue;

            // To prevent U-turns, we need to know where we came from.
            int px = -1, py = -1;
            int prevState = parentState[curState];
            if (prevState != -1) {
                const int prevCell = prevState / 3;
                px = prevCell % maxW;
                py = prevCell / maxW;
            }

            for (int i = 0; i < 4; i++) {
                int nx = current.x + dx[i];
                int ny = current.y + dy[i];
                
                if (nx == px && ny == py) continue; // Prevent 180-degree U-turn
                
                if (nx < 0 || nx >= maxW || ny < 0 || ny >= maxH) continue;

                int nextDir = (dx[i] != 0) ? 1 : 2; 

                // Enforce "one straight outside" rule for the start 
                // (the move from the first belt cell must match the port exit direction)
                // if (current.x == startX && current.y == startY) {
                //     if (nextDir != current.dir) continue;
                // }
                
                const auto& nextCell = gridMap[cellIdx(nx, ny)];
                if (nextCell.hasBuilding()) {
                    continue;
                }
                if (hasSameAxisBelt(nextCell, nextDir)) {
                    continue; 
                }

                float addedCost = 1.0f;
                if (current.dir != 0 && current.dir != nextDir) addedCost += bendWeight;
                
                float newCost = current.g + addedCost;
                const int nextState = stateIdx(nx, ny, nextDir);

                if (newCost < costSoFar[nextState]) {
                    costSoFar[nextState] = newCost;
                    float h = (float)(std::abs(nx - bestDst.x) + std::abs(ny - bestDst.y));
                    open.push({nx, ny, nextDir, newCost, newCost + h});
                    parentState[nextState] = curState;
                }
            }
        }

        auto& rNet = results[netIdx];
        rNet.success = found;

        if (found) {
            std::vector<Port> path;
            int curr = bestEndState;
            
            path.push_back(bestDst);
            while (curr != -1) {
                const int cell = curr / 3;
                const int cx = cell % maxW;
                const int cy = cell / maxW;
                if (cx == startX && cy == startY) break;
                path.push_back({cx, cy, 0, 0});
                curr = parentState[curr];
            }
            path.push_back({startX, startY, 0, 0});
            path.push_back(bestSrc);
            std::reverse(path.begin(), path.end());
            rNet.path = path;
            rNet.length = (int)path.size();

            // Calculate metrics for this path
            int bends = 0;
            if (path.size() >= 3) {
                for (size_t i = 1; i < path.size() - 1; i++) {
                    int px = path[i - 1].x, py = path[i - 1].y;
                    int cx = path[i].x, cy = path[i].y;
                    int nx = path[i + 1].x, ny = path[i + 1].y;
                    
                    // Bend: direction changes between (p->c) and (c->n)
                    if ((cx - px) * (ny - cy) - (cy - py) * (nx - cx) != 0) {
                        bends++;
                    }
                }
            }

            rNet.bends = bends;

            DEBUG_LOG("ROUTER", "Net " << netIdx << " SUCCESS | Src(" << bestSrc.x << "," << bestSrc.y 
                      << ") -> Dst(" << bestDst.x << "," << bestDst.y << ") | Length: " << rNet.length 
                      << " | Bends: " << bends);
            // Store result in cache if available
            if (cache != nullptr) {
                RouteCacheKey key{netIdx, src->x, src->y, src->rotation,
                                 dst->x, dst->y, dst->rotation,
                                 bestSrcIdx, bestDstIdx, maxW, maxH};
                cache->put(key, rNet);
            }

            int intersections = 0;
            for (size_t i = 1; i < path.size() - 1; i++) {
                int curX = path[i].x;
                int curY = path[i].y;
                int pX = path[i - 1].x;
                int dir = (curX != pX) ? 1 : 2;
                auto& cell = gridMap[cellIdx(curX, curY)];
                if (dir == 1) {
                    if (cell.hasVertBelt()) intersections++;
                    cell.setHorzBelt();
                }
                if (dir == 2) {
                    if (cell.hasHorzBelt()) intersections++;
                    cell.setVertBelt();
                }
            }
            rNet.intersections = intersections;
        } else {
            DEBUG_LOG("ROUTER", "Net " << netIdx << " FAILED | No path found from src(" 
                      << bestSrc.x << "," << bestSrc.y << ") to dst(" << bestDst.x << "," << bestDst.y << ")");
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
