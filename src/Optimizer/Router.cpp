/** @file Router.cpp - A* pathfinding for orthogonal conveyor belts. */
#include "Router.h"
#include "../Core/Debug.h"
#include <queue>
#include <map>
#include <set>
#include <algorithm>
#include <cmath>
#include <tuple>
#include <numeric>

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
                                        float bendWeight, float intersectWeight,
                                        bool enableDynamicPorts,
                                        RouteCache* cache) {
    DEBUG_LOG("ROUTER", "Starting routing for " << nets.size() << " nets on " << gridW << "x" << gridH << " grid");

    std::vector<RoutedNet> results;
    
    int maxW = gridW, maxH = gridH;

    auto idx = [maxW](int x, int y) { return y * maxW + x; };
    std::vector<CellState> gridMap(maxW * maxH);
    std::set<std::pair<int, int>> usedPorts;

    std::map<int, const FacilityNode*> nodeById;
    for (const auto& n : nodes) {
        nodeById[n.id] = &n;
        for (int y = n.y; y < n.y + n.getH(); y++) {
            for (int x = n.x; x < n.x + n.getW(); x++) {
                if (y >= 0 && y < maxH && x >= 0 && x < maxW) {
                    gridMap[idx(x, y)].setBuilding();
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

    // Pre-allocate results with failed status
    results.reserve(nets.size());
    for (size_t i = 0; i < nets.size(); i++) {
        RoutedNet rn;
        rn.netIdx = (int)i;
        rn.success = false;
        results.push_back(rn);
    }

    std::map<std::pair<int, int>, std::string> srcPortItem;
    std::map<std::pair<int, int>, std::string> dstPortItem;
    for (const auto& n : nets) {
        if (n.srcPortIdx != -1) srcPortItem[{n.srcId, n.srcPortIdx}] = n.itemId;
        if (n.dstPortIdx != -1) dstPortItem[{n.dstId, n.dstPortIdx}] = n.itemId;
    }

    for (int netIdx : netOrder) {
        const auto& net = nets[netIdx];
        const FacilityNode* src = nodeById[net.srcId];
        const FacilityNode* dst = nodeById[net.dstId];
        if (!src || !dst) continue;

        auto srcOuts = src->getWorldOutputs();
        auto dstIns = dst->getWorldInputs();

        Port bestSrc = {0,0};
        Port bestDst = {0,0};
        int bestSrcIdx = -1;
        int bestDstIdx = -1;
        float minDist = 1e9f;

        for (size_t i = 0; i < srcOuts.size(); i++) {
            if (!enableDynamicPorts && net.srcPortIdx != -1 && net.srcPortIdx != (int)i) continue;
            auto itSrc = srcPortItem.find({net.srcId, (int)i});
            if (itSrc != srcPortItem.end() && itSrc->second != net.itemId) continue;

            auto po = srcOuts[i];
            if (usedPorts.count({po.x, po.y})) continue;

            for (size_t j = 0; j < dstIns.size(); j++) {
                if (!enableDynamicPorts && net.dstPortIdx != -1 && net.dstPortIdx != (int)j) continue;
                auto itDst = dstPortItem.find({net.dstId, (int)j});
                if (itDst != dstPortItem.end() && itDst->second != net.itemId) continue;

                auto pi = dstIns[j];
                if (usedPorts.count({pi.x, pi.y})) continue;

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
        if (minDist == 1e9f) continue; 
        
        auto& currentRoute = results[netIdx];
        currentRoute.srcPortIdx = bestSrcIdx;
        currentRoute.dstPortIdx = bestDstIdx;
        
        usedPorts.insert({bestSrc.x, bestSrc.y});
        usedPorts.insert({bestDst.x, bestDst.y});

        // Check cache if available
        if (cache != nullptr) {
            RouteCacheKey key{netIdx, src->x, src->y, src->rotation,
                             dst->x, dst->y, dst->rotation,
                             bestSrcIdx, bestDstIdx, maxW, maxH};
            auto cachedResult = cache->get(key);
            if (cachedResult.has_value()) {
                // Cache hit - use cached route
                auto& rNet = results[netIdx];
                rNet = cachedResult.value();
                rNet.netIdx = netIdx; // Ensure netIdx is correct
                rNet.srcPortIdx = bestSrcIdx;
                rNet.dstPortIdx = bestDstIdx;
                
                // Update grid map with cached path
                if (rNet.success && rNet.path.size() > 2) {
                    for (size_t i = 1; i < rNet.path.size() - 1; i++) {
                        int curX = rNet.path[i].x;
                        int curY = rNet.path[i].y;
                        int pX = rNet.path[i - 1].x;
                        
                        int dir = (curX != pX) ? 1 : 2;
                        if (dir == 1) gridMap[idx(curX, curY)].setHorzBelt();
                        if (dir == 2) gridMap[idx(curX, curY)].setVertBelt();
                    }
                }
                continue; // Skip A* search
            }
        }

        if (bestSrc.x < 0 || bestSrc.y < 0 || bestDst.x < 0 || bestDst.y < 0 ||
            bestSrc.x >= maxW || bestSrc.y >= maxH || bestDst.x >= maxW || bestDst.y >= maxH) continue;

        if (bestSrc.x + bestSrc.dx == bestDst.x && bestSrc.y + bestSrc.dy == bestDst.y) {
            continue;
        }

        int startX = bestSrc.x + bestSrc.dx;
        int startY = bestSrc.y + bestSrc.dy;
        int endX = bestDst.x + bestDst.dx;
        int endY = bestDst.y + bestDst.dy;

        if (startX < 0 || startY < 0 || startX >= maxW || startY >= maxH) continue;
        if (endX < 0 || endY < 0 || endX >= maxW || endY >= maxH) continue;
        if (gridMap[idx(startX, startY)].hasBuilding() || gridMap[idx(endX, endY)].hasBuilding()) continue;

        std::priority_queue<AState, std::vector<AState>, std::greater<AState>> open;
        std::vector<std::vector<std::vector<float>>> costSoFar(maxH, std::vector<std::vector<float>>(maxW, std::vector<float>(3, 1e9f)));
        std::map<std::tuple<int,int,int>, std::tuple<int,int,int>> cameFrom;

        int startDir = (bestSrc.dx != 0) ? 1 : 2;
        float minD = (float)(std::abs(startX - endX) + std::abs(startY - endY));
        open.push({startX, startY, startDir, 0.0f, minD});
        costSoFar[startY][startX][startDir] = 0.0f;

        int dx[4] = {1, -1, 0, 0};
        int dy[4] = {0, 0, 1, -1};
        
        bool found = false;
        std::tuple<int,int,int> bestEndNode;

        while (!open.empty()) {
            AState current = open.top();
            open.pop();

            if (current.x == endX && current.y == endY) {
                // Ensure the final approach direction into endX/endY allows entering bestDst correctly
                int requiredApproachDir = (bestDst.dx != 0) ? 1 : 2;
                if (current.dir == requiredApproachDir) {
                    found = true;
                    bestEndNode = std::make_tuple(current.x, current.y, current.dir);
                    break;
                }
            }

            if (current.g > costSoFar[current.y][current.x][current.dir]) continue;

            // To prevent U-turns, we need to know where we came from
            auto parentIt = cameFrom.find(std::make_tuple(current.x, current.y, current.dir));
            int px = -1, py = -1;
            if (parentIt != cameFrom.end()) {
                px = std::get<0>(parentIt->second);
                py = std::get<1>(parentIt->second);
            }

            for (int i = 0; i < 4; i++) {
                int nx = current.x + dx[i];
                int ny = current.y + dy[i];
                
                if (nx == px && ny == py) continue; // Prevent 180-degree U-turn
                
                if (nx < 0 || nx >= maxW || ny < 0 || ny >= maxH) continue;

                int nextDir = (dx[i] != 0) ? 1 : 2; 

                // Enforce "one straight outside" rule for the start 
                // (the move from the first belt cell must match the port exit direction)
                if (current.x == startX && current.y == startY) {
                    if (nextDir != current.dir) continue;
                }
                
                if (gridMap[idx(nx, ny)].hasBuilding()) continue;

                if (nextDir == 1 && gridMap[idx(nx, ny)].hasHorzBelt()) continue; 
                if (nextDir == 2 && gridMap[idx(nx, ny)].hasVertBelt()) continue; 

                float addedCost = 1.0f;
                if (current.dir != 0 && current.dir != nextDir) addedCost += bendWeight;
                if (nextDir == 1 && gridMap[idx(nx, ny)].hasVertBelt()) addedCost += intersectWeight;
                if (nextDir == 2 && gridMap[idx(nx, ny)].hasHorzBelt()) addedCost += intersectWeight;
                
                float newCost = current.g + addedCost;

                if (newCost < costSoFar[ny][nx][nextDir]) {
                    costSoFar[ny][nx][nextDir] = newCost;
                    float h = (float)(std::abs(nx - bestDst.x) + std::abs(ny - bestDst.y));
                    open.push({nx, ny, nextDir, newCost, newCost + h});
                    cameFrom[std::make_tuple(nx, ny, nextDir)] = std::make_tuple(current.x, current.y, current.dir);
                }
            }
        }

        auto& rNet = results[netIdx];
        rNet.success = found;

        if (found) {
            std::vector<Port> path;
            auto curr = bestEndNode;
            
            path.push_back(bestDst);
            while (std::get<0>(curr) != startX || std::get<1>(curr) != startY) {
                path.push_back({std::get<0>(curr), std::get<1>(curr), 0, 0});
                curr = cameFrom[curr];
            }
            path.push_back({startX, startY, 0, 0});
            path.push_back(bestSrc);
            std::reverse(path.begin(), path.end());
            rNet.path = path;
            rNet.length = (int)path.size();

            // Calculate metrics for this path
            int bends = 0;
            int intersections = 0;
            if (path.size() >= 3) {
                for (size_t i = 1; i < path.size() - 1; i++) {
                    int px = path[i - 1].x, py = path[i - 1].y;
                    int cx = path[i].x, cy = path[i].y;
                    int nx = path[i + 1].x, ny = path[i + 1].y;
                    
                    // Bend: direction changes between (p->c) and (c->n)
                    if ((cx - px) * (ny - cy) - (cy - py) * (nx - cx) != 0) {
                        bends++;
                    }

                    // Intersection: current cell already has a perpendicular belt
                    int nextDir = (nx != cx) ? 1 : 2; // 1=Horz, 2=Vert
                    if (nextDir == 1 && gridMap[idx(cx, cy)].hasVertBelt()) intersections++;
                    if (nextDir == 2 && gridMap[idx(cx, cy)].hasHorzBelt()) intersections++;
                }
            }
            rNet.bends = bends;
            rNet.intersections = intersections;

            DEBUG_LOG("ROUTER", "Net " << netIdx << " SUCCESS | Src(" << bestSrc.x << "," << bestSrc.y 
                      << ") -> Dst(" << bestDst.x << "," << bestDst.y << ") | Length: " << rNet.length 
                      << " | Bends: " << bends << " | Intersections: " << intersections);
            // Store result in cache if available
            if (cache != nullptr) {
                RouteCacheKey key{netIdx, src->x, src->y, src->rotation,
                                 dst->x, dst->y, dst->rotation,
                                 bestSrcIdx, bestDstIdx, maxW, maxH};
                cache->put(key, rNet);
            }

            for (size_t i = 1; i < path.size() - 1; i++) {
                int curX = path[i].x;
                int curY = path[i].y;
                int pX = path[i - 1].x;
                int pY = path[i - 1].y;
                int dir = (curX != pX) ? 1 : 2;
                if (dir == 1) gridMap[idx(curX, curY)].setHorzBelt();
                if (dir == 2) gridMap[idx(curX, curY)].setVertBelt();
            }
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
