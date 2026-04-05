/** 
 * @file CompactorSA.cpp - Simulated Annealing core optimization loop. 
 * MT-SA strategy adapted from: 
 * Vales et al. (2003), "A parallel optimization approach for controlling 
 * allele diversity in conservation schemes," Mathematical Biosciences.
 */
#include "CompactorSA.h"
#include "StateHelpers.h"
#include "../Core/Debug.h"
#include "Router.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <random>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>

void CompactorSA::init(const std::vector<FacilityNode>& n, const std::vector<LogicNet>& ne, FixedOutlineGrid& g) {
    DEBUG_LOG("SA", "Initializing optimizer with " << n.size() << " nodes, " << ne.size() << " nets");
    DEBUG_LOG("SA", "Grid dimensions: " << g.width << "x" << g.height);
    
    currentState.nodes = n;
    nets = &ne;
    grid = &g;

    mappedNetIndices.clear();
    for (const auto& net : ne) {
        int s = -1, d = -1;
        for (size_t i = 0; i < currentState.nodes.size(); i++) {
            if (currentState.nodes[i].id == net.srcId) s = (int)i;
            if (currentState.nodes[i].id == net.dstId) d = (int)i;
        }
        if (s != -1 && d != -1) mappedNetIndices.push_back({s, d});
    }

    initialState_ = currentState.nodes;
    portCache.clear(); // Clear port cache on init
    {
        std::lock_guard<std::mutex> lock(routeCacheMutex);
        routeCache.clear();
    }
    routeBuffer.clear();
    nodeSnapshots.clear();
    routeBuffer.reserve(ne.size());
    nodeSnapshots.reserve(n.size());
    refreshState();
    
    DEBUG_LOG("SA", "Initial state energy: " << currentState.energy);
    DEBUG_LOG("SA", "  Overlap: " << currentState.curOverlap 
              << " | OOB: " << currentState.curOOB 
              << " | Unrouted: " << currentState.curUnrouted);
    
    bestState.clear();
    bestGridWidth = -1;
    bestGridHeight = -1;
    bestStateIsStale = false;
    iterationCount = 0;
    temperature = config.initialTemp;
    isRunning = false;
}

void CompactorSA::getLatestNodes(std::vector<FacilityNode>& outNodes) const {
    std::shared_lock<std::shared_mutex> lock(stateMutex);
    outNodes = currentState.nodes;
}

void CompactorSA::start() {
    DEBUG_LOG("SA", "Starting optimization");
    DEBUG_LOG("SA", "Temperature: " << config.initialTemp << " | Cooling: " << config.coolingRate);
    
    isRunning = true;
    iterationCount = 0;
    
    // Don't clear bestState if it was loaded from a saved layout (preserve user's work)
    // Only clear if starting fresh
    if (bestState.nodes.empty()) {
        bestState.clear();
    }
    bestGridWidth = grid ? grid->width : -1;
    bestGridHeight = grid ? grid->height : -1;

    // If no best state exists and initial state is valid, save it
    // This preserves manually-placed valid layouts in GUI mode
    refreshState();
    if (bestState.nodes.empty()) {
        // Use shared helper to check if initial state should be saved as best
        if (OptimizerHelpers::tryUpdateBestState(*this, currentState)) {
            DEBUG_LOG("SA", "Initial state is valid, saved as best state (energy: " << currentState.energy << ")");
        }
    } else {
        DEBUG_LOG("SA", "Preserving existing best state (energy: " << bestState.energy << ")");
    }

    snapshotState = currentState.nodes;
}

void CompactorSA::stop() {
    isRunning = false;
}

void CompactorSA::reset() {
    isRunning = false;
    currentState.nodes = initialState_;
    temperature = 1000.0f;
    iterationCount = 0;
    
    refreshState();
    bestState.clear();
    bestGridWidth = -1;
    bestGridHeight = -1;
    bestStateIsStale = false;
    snapshotState.clear();
}

void CompactorSA::restoreSnapshot() {
    isRunning = false;
    if (!snapshotState.empty()) {
        currentState.nodes = snapshotState;
        
        refreshState();
        iterationCount = 0;
    }
}

void CompactorSA::invalidateBestState() {
    bestStateIsStale = true;
}

bool CompactorSA::hasBestState() const {
    return (bestState.energy < 1000000000000000LL) && !bestStateIsStale;
}

int CompactorSA::calcWireLength() const {
    return calcWireLength(currentState.nodes);
}

int CompactorSA::calcWireLength(const std::vector<FacilityNode>& nodes, PortPairCache* cacheOverride) const {
    int total = 0;
    std::set<std::pair<int, int>> usedPorts;
    
    // Use thread-local cache if provided, otherwise use shared cache
    PortPairCache* cache = cacheOverride ? cacheOverride : &portCache;

    for (size_t netIdx = 0; netIdx < mappedNetIndices.size(); netIdx++) {
        const auto& netP = mappedNetIndices[netIdx];
        const auto& a = nodes[netP.first];
        const auto& b = nodes[netP.second];

        auto aOuts = a.getWorldOutputs();
        auto bIns = b.getWorldInputs();
        
        int minDist = 1000000000;
        std::pair<int, int> bestPo, bestPi;
        int bestSrcIdx = -1, bestDstIdx = -1;

        // Check cache first if both nodes haven't moved recently
        auto cacheIt = cache->bestPairs.find(netIdx);
        if (cacheIt != cache->bestPairs.end()) {
            int srcIdx = cacheIt->second.first;
            int dstIdx = cacheIt->second.second;
            
            // Validate cached indices are still valid
            if (srcIdx >= 0 && srcIdx < (int)aOuts.size() && 
                dstIdx >= 0 && dstIdx < (int)bIns.size()) {
                const auto& po = aOuts[srcIdx];
                const auto& pi = bIns[dstIdx];
                
                if (!usedPorts.count({po.x, po.y}) && !usedPorts.count({pi.x, pi.y})) {
                    // Cache hit - use cached port pair
                    minDist = std::abs(po.x - pi.x) + std::abs(po.y - pi.y);
                    bestPo = {po.x, po.y};
                    bestPi = {pi.x, pi.y};
                    bestSrcIdx = srcIdx;
                    bestDstIdx = dstIdx;
                }
            }
        }
        
        // Cache miss or invalidated - do expensive O(P²) port matching
        if (minDist == 1e9f) {
            for (size_t srcIdx = 0; srcIdx < aOuts.size(); srcIdx++) {
                const auto& po = aOuts[srcIdx];
                if (usedPorts.count({po.x, po.y})) continue;
                
                for (size_t dstIdx = 0; dstIdx < bIns.size(); dstIdx++) {
                    const auto& pi = bIns[dstIdx];
                    if (usedPorts.count({pi.x, pi.y})) continue;
                    
                    float dist = std::abs(po.x - pi.x) + std::abs(po.y - pi.y);
                    if (dist < minDist) { 
                        minDist = dist; 
                        bestPo = {po.x, po.y};
                        bestPi = {pi.x, pi.y};
                        bestSrcIdx = srcIdx;
                        bestDstIdx = dstIdx;
                    }
                }
            }
            
            // Update cache with new best pair
            if (bestSrcIdx >= 0 && bestDstIdx >= 0) {
                cache->bestPairs[netIdx] = {bestSrcIdx, bestDstIdx};
            }
        }
        
        // Fallback to center distance if no ports exist or all are used
        if (minDist == 1000000000) {
            minDist = std::abs(a.x - b.x) + std::abs(a.y - b.y);
        } else {
            usedPorts.insert(bestPo);
            usedPorts.insert(bestPi);
        }
        total += minDist;
    }
    return total;
}

int CompactorSA::calcSimplifiedWireLength() const {
    return calcSimplifiedWireLength(currentState.nodes);
}

int CompactorSA::calcSimplifiedWireLength(const std::vector<FacilityNode>& nodes) const {
    int total = 0;
    for (const auto& netP : mappedNetIndices) {
        const auto& a = nodes[netP.first];
        const auto& b = nodes[netP.second];
        total += std::abs(a.x - b.x) + std::abs(a.y - b.y);
    }
    return total;
}

int CompactorSA::calcOverlapArea() const {
    constexpr int kCellSize = 8;
    auto key = [](int bx, int by) -> uint64_t {
        return (static_cast<uint64_t>(static_cast<uint32_t>(bx)) << 32) |
               static_cast<uint64_t>(static_cast<uint32_t>(by));
    };

    std::unordered_map<uint64_t, std::vector<int>> buckets;
    buckets.reserve(currentState.nodes.size() * 2 + 1);

    for (int i = 0; i < (int)currentState.nodes.size(); ++i) {
        const auto& n = currentState.nodes[i];
        int x0 = n.x / kCellSize;
        int y0 = n.y / kCellSize;
        int x1 = (n.x + n.getW()) / kCellSize;
        int y1 = (n.y + n.getH()) / kCellSize;
        for (int by = y0; by <= y1; ++by) {
            for (int bx = x0; bx <= x1; ++bx) {
                buckets[key(bx, by)].push_back(i);
            }
        }
    }

    int total = 0;
    std::unordered_set<uint64_t> seenPairs;
    seenPairs.reserve(currentState.nodes.size() * 4 + 1);

    for (const auto& entry : buckets) {
        const auto& vec = entry.second;
        for (size_t i = 0; i < vec.size(); ++i) {
            for (size_t j = i + 1; j < vec.size(); ++j) {
                int a = vec[i], b = vec[j];
                if (a > b) std::swap(a, b);
                uint64_t pairKey = (static_cast<uint64_t>(a) << 32) | static_cast<uint32_t>(b);
                if (!seenPairs.insert(pairKey).second) continue;
                total += currentState.nodes[a].overlapArea(currentState.nodes[b]);
            }
        }
    }

    return total;
}

int CompactorSA::calcOverlapAreaForNode(const FacilityNode& node, int skipIdx) const {
    constexpr int kCellSize = 8;
    auto key = [](int bx, int by) -> uint64_t {
        return (static_cast<uint64_t>(static_cast<uint32_t>(bx)) << 32) |
               static_cast<uint64_t>(static_cast<uint32_t>(by));
    };

    std::unordered_map<uint64_t, std::vector<int>> buckets;
    buckets.reserve(currentState.nodes.size() * 2 + 1);

    for (int i = 0; i < (int)currentState.nodes.size(); ++i) {
        if (i == skipIdx) continue;
        const auto& n = currentState.nodes[i];
        int x0 = n.x / kCellSize;
        int y0 = n.y / kCellSize;
        int x1 = (n.x + n.getW()) / kCellSize;
        int y1 = (n.y + n.getH()) / kCellSize;
        for (int by = y0; by <= y1; ++by) {
            for (int bx = x0; bx <= x1; ++bx) {
                buckets[key(bx, by)].push_back(i);
            }
        }
    }

    std::unordered_set<int> candidates;
    int nx0 = node.x / kCellSize;
    int ny0 = node.y / kCellSize;
    int nx1 = (node.x + node.getW()) / kCellSize;
    int ny1 = (node.y + node.getH()) / kCellSize;
    for (int by = ny0; by <= ny1; ++by) {
        for (int bx = nx0; bx <= nx1; ++bx) {
            auto it = buckets.find(key(bx, by));
            if (it == buckets.end()) continue;
            for (int idx : it->second) candidates.insert(idx);
        }
    }

    int total = 0;
    for (int idx : candidates) {
        total += node.overlapArea(currentState.nodes[idx]);
    }
    return total;
}


int CompactorSA::calcPowerPenalty() const {
    return calcPowerPenalty(currentState.nodes);
}

int CompactorSA::calcPowerPenalty(const std::vector<FacilityNode>& nodes) const {
    auto floorDiv = [](int value, int divisor) {
        if (value >= 0) return value / divisor;
        return -(((-value) + divisor - 1) / divisor);
    };

    constexpr int kCellSize = 12;
    int violations = 0;
    std::vector<const FacilityNode*> pylons;
    std::unordered_map<uint64_t, std::vector<const FacilityNode*>> pylonBuckets;
    auto key = [](int bx, int by) -> uint64_t {
        return (static_cast<uint64_t>(static_cast<uint32_t>(bx)) << 32) |
               static_cast<uint64_t>(static_cast<uint32_t>(by));
    };

    for (const auto& n : nodes) {
        if (n.typeId != PYLON_ID) continue;
        pylons.push_back(&n);
        int cx = n.x + n.getW() / 2;
        int cy = n.y + n.getH() / 2;
        pylonBuckets[key(floorDiv(cx, kCellSize), floorDiv(cy, kCellSize))].push_back(&n);
    }

    for (const auto& n : nodes) {
        if (n.typeId == PYLON_ID) continue;
        const auto* ft = GameData::instance().getFacilityType(n.typeId);
        if (!ft || ft->powerConsumption <= 0) continue;

        bool powered = false;

        int queryMinX = floorDiv(n.x - (int)PYLON_RANGE, kCellSize);
        int queryMaxX = floorDiv(n.x + n.getW() + (int)PYLON_RANGE, kCellSize);
        int queryMinY = floorDiv(n.y - (int)PYLON_RANGE, kCellSize);
        int queryMaxY = floorDiv(n.y + n.getH() + (int)PYLON_RANGE, kCellSize);

        for (int by = queryMinY; by <= queryMaxY && !powered; ++by) {
            for (int bx = queryMinX; bx <= queryMaxX && !powered; ++bx) {
                auto it = pylonBuckets.find(key(bx, by));
                if (it == pylonBuckets.end()) continue;
                for (const auto* p : it->second) {
            // Create a temporary node representing the pylon's power range
            FacilityNode rangeNode;
            rangeNode.x = p->x - (int)PYLON_RANGE + 1;
            rangeNode.y = p->y - (int)PYLON_RANGE + 1;
            rangeNode.baseW = p->getW() + 2 * ((int)PYLON_RANGE - 1);
            rangeNode.baseH = p->getH() + 2 * ((int)PYLON_RANGE - 1);
            rangeNode.rotation = 0;

            // Check if facility overlaps with pylon's power range
            if (n.overlapArea(rangeNode) > 0) {
                powered = true;
                break;
            }
                }
            }
        }

        if (!powered) violations += 1;
    }
    return violations;
}

std::vector<RoutedNet> CompactorSA::evaluateRoutes(const std::vector<FacilityNode>& nodesToRoute) const {
    std::lock_guard<std::mutex> lock(routeCacheMutex);
    routeBuffer = Router::routeAll(nodesToRoute, *nets, grid->width, grid->height,
                                   static_cast<float>(config.zeta),
                                   static_cast<float>(config.eta),
                                   config.enableDynamicPorts,
                                   &routeCache);
    return routeBuffer;
}

void CompactorSA::recalculateNetMetrics(int& outUnrouted, int& outBends, int& outIntersections) const {
    outUnrouted = (int)nets->size();
    outBends = 0;
    outIntersections = 0;
    if (grid && config.epsilon > 0) {
        auto routes = evaluateRoutes(currentState.nodes);
        for (const auto& r : routes) {
            if (r.success) {
                outUnrouted--;
                outBends += r.bends;
                outIntersections += r.intersections;
            }
        }
    }
}

void CompactorSA::syncState(const std::vector<FacilityNode>& externalNodes, const std::vector<RoutedNet>& routedNets) {
    std::unique_lock<std::shared_mutex> lock(stateMutex);
    currentState.nodes = externalNodes;
    currentState.routing = routedNets;
    
    // Basic stats from nodes - all return int now
    currentState.curWireLen = calcWireLength();
    currentState.curOverlap = calcOverlapArea();
    currentState.curOOB = grid ? grid->calcOutOfBoundsPenalty(currentState.nodes) : 0;
    currentState.curPowerPenalty = calcPowerPenalty();
    currentState.gridW = grid ? grid->width : -1;
    currentState.gridH = grid ? grid->height : -1;

    // Routing stats
    if (!routedNets.empty()) {
        currentState.curUnrouted = (int)nets->size();
        currentState.curBends = 0;
        currentState.curIntersections = 0;
        for (const auto& r : routedNets) {
            if (r.success) {
                currentState.curUnrouted--;
                currentState.curBends += r.bends;
                currentState.curIntersections += r.intersections;
            }
        }
    } else {
        recalculateNetMetrics(currentState.curUnrouted, currentState.curBends, currentState.curIntersections);
    }
    currentState.routingIsEstimated = false; // syncState always uses actual routing data

    // Energy calculation with int64_t to prevent overflow
    currentState.energy = (int64_t)config.alpha * currentState.curWireLen + 
                          (int64_t)config.beta * currentState.curOverlap + 
                          (int64_t)config.gamma * currentState.curOOB + 
                          (int64_t)config.epsilon * currentState.curUnrouted + 
                          (int64_t)config.zeta * currentState.curBends + 
                          (int64_t)config.eta * currentState.curIntersections +
                          (int64_t)config.theta * currentState.curPowerPenalty;
}

void CompactorSA::refreshState() {
    std::unique_lock<std::shared_mutex> lock(stateMutex);
    currentState.routing.clear(); // Clear routing since we're only updating metrics
    currentState.curWireLen = calcWireLength();
    currentState.curOverlap = calcOverlapArea();
    currentState.curOOB = grid ? grid->calcOutOfBoundsPenalty(currentState.nodes) : 0;
    currentState.curPowerPenalty = calcPowerPenalty();
    currentState.gridW = grid ? grid->width : -1;
    currentState.gridH = grid ? grid->height : -1;
    
    recalculateNetMetrics(currentState.curUnrouted, currentState.curBends, currentState.curIntersections);
    currentState.routingIsEstimated = false; // recalculateNetMetrics uses actual A* routing
    
    // Energy calculation with int64_t to prevent overflow
    currentState.energy = (int64_t)config.alpha * currentState.curWireLen + 
                          (int64_t)config.beta * currentState.curOverlap + 
                          (int64_t)config.gamma * currentState.curOOB + 
                          (int64_t)config.epsilon * currentState.curUnrouted + 
                          (int64_t)config.zeta * currentState.curBends + 
                          (int64_t)config.eta * currentState.curIntersections +
                          (int64_t)config.theta * currentState.curPowerPenalty;
}

void CompactorSA::runBatch(int stepsPerFrame) {
    if (!isRunning || !nets || !grid) return;
    if (temperature < config.minTemperature) {
        stopAndRestoreBest();
        return;
    }

    int n = (int)currentState.nodes.size();
    if (n == 0) return;

    const auto sliceStart = std::chrono::steady_clock::now();
    constexpr auto kMaxSlice = std::chrono::milliseconds(12);

    for (int step = 0; step < stepsPerFrame; step++) {
        perturbRandom();
        temperature *= config.coolingRate;
        iterationCount++;

        if (temperature < config.minTemperature) {
            stopAndRestoreBest();
            break;
        }

        // Keep GUI responsive by avoiding long single-frame SA batches.
        if ((step & 15) == 15 && (std::chrono::steady_clock::now() - sliceStart) >= kMaxSlice) {
            break;
        }
    }
}

void CompactorSA::runHeadless(int totalSteps) {
    if (!nets || !grid) return;
    for (int i = 0; i < totalSteps; i++) {
        perturbRandom();
        temperature *= config.coolingRate;
        iterationCount++;
        if (temperature < config.minTemperature) {
            stopAndRestoreBest();
            return;
        }
    }

    stopAndRestoreBest();
}

void CompactorSA::stopAndRestoreBest() {
    // Only restore if we have a valid best state
    // Check validity explicitly (not just node count or energy)
    const bool bestIsValid = !bestState.nodes.empty() && 
                             bestState.curOverlap == 0 && 
                             bestState.curOOB == 0 && 
                             bestState.curUnrouted == 0 && 
                             bestState.curPowerPenalty == 0;
    
    if (bestIsValid) {
        DEBUG_LOG("SA", "RESTORING BEST STATE | Energy: " << bestState.energy 
                  << " | Nodes: " << bestState.nodes.size()
                  << " | Routing: " << bestState.routing.size()
                  << " | Grid: " << bestGridWidth << "x" << bestGridHeight
                  << " | Valid: YES");
        currentState = bestState;
        DEBUG_LOG("SA", "After restore | Current energy: " << currentState.energy
                  << " | Current nodes: " << currentState.nodes.size());
        
#ifdef DEBUG_OUTPUT
        // Validation: Ensure currentState matches bestState after restoration
        if (currentState.energy != bestState.energy) {
            DEBUG_LOG("SA", "ERROR: Energy mismatch after restore! Current: " 
                      << currentState.energy << " vs Best: " << bestState.energy);
        }
        if (currentState.nodes.size() != bestState.nodes.size()) {
            DEBUG_LOG("SA", "ERROR: Node count mismatch after restore!");
        }
#endif
    } else {
        // No valid best state - keep current state as-is
        if (!bestState.nodes.empty()) {
            DEBUG_LOG("SA", "WARNING: bestState exists but is INVALID! "
                      << "Overlap=" << bestState.curOverlap
                      << " OOB=" << bestState.curOOB
                      << " Unrouted=" << bestState.curUnrouted
                      << " Power=" << bestState.curPowerPenalty
                      << " - NOT restoring");
        } else {
            DEBUG_LOG("SA", "WARNING: No best state found during optimization - keeping current state");
        }
    }
    isRunning = false;
}

void CompactorSA::perturbRandom() {
    ThreadState ts;
    static_cast<LayoutState&>(ts) = currentState;

    perturbLocal(ts, temperature, rng_);

    currentState = ts;

    // Use shared helper to update bestState (same logic as MT-SA's syncPush)
    OptimizerHelpers::tryUpdateBestState(*this, currentState);
}

void CompactorSA::perturbLocal(ThreadState& state, float T, std::mt19937& localRng, RouteCache* routeCacheOverride) {
    int n = (int)state.nodes.size();
    if (n == 0) return;

    std::uniform_int_distribution<int> nodeDist(0, n - 1);
    std::uniform_int_distribution<int> actionDist(0, 2);
    int action = actionDist(localRng);

    int idxA = nodeDist(localRng);
    int idxB = nodeDist(localRng);

    FacilityNode oldNodeA = state.nodes[idxA];
    FacilityNode oldNodeB = state.nodes[idxB];

    auto calcLocalOverlapForNode = [&](const FacilityNode& node, int skipIdx) {
        int area = 0;
        for (int i = 0; i < (int)state.nodes.size(); i++) {
            if (i == skipIdx) continue;
            area += node.overlapArea(state.nodes[i]);
        }
        return area;
    };

    int oldOverlapA = calcLocalOverlapForNode(oldNodeA, idxA);
    int oldOOBA = grid ? grid->calcOutOfBoundsPenalty(oldNodeA) : 0;
    
    int oldOverlapB = 0, oldOOBB = 0;
    if (action == 0 && idxA != idxB) {
        oldOverlapB = calcLocalOverlapForNode(oldNodeB, idxB);
        oldOOBB = grid ? grid->calcOutOfBoundsPenalty(oldNodeB) : 0;
    }

    const char* actionName = (action == 0) ? "SWAP" : (action == 1) ? "ROTATE" : "MOVE";
    
    switch (action) {
        case 0: {
            // Swap positions of two random nodes
            if (idxA != idxB) {
                std::swap(state.nodes[idxA].x, state.nodes[idxB].x);
                std::swap(state.nodes[idxA].y, state.nodes[idxB].y);
                state.nodes[idxA].invalidatePortCache();
                state.nodes[idxB].invalidatePortCache();
            } else return;
            break;
        }
        case 1: {
            state.nodes[idxA].rotation = (state.nodes[idxA].rotation + 90) % 360;
            state.nodes[idxA].invalidatePortCache();
            break;
        }
        case 2: {
            std::uniform_int_distribution<int> xDist(-2, grid->width + 4);
            std::uniform_int_distribution<int> yDist(-2, grid->height + 4);
            state.nodes[idxA].x = xDist(localRng);
            state.nodes[idxA].y = yDist(localRng);
            state.nodes[idxA].invalidatePortCache();
            break;
        }
    }

    // Route-cache invalidation by affected node IDs (keeps cache bounded without full clear).
    if (routeCacheOverride == nullptr) {
        std::lock_guard<std::mutex> lock(routeCacheMutex);
        auto invalidateByNodeId = [&](int nodeId) {
            for (size_t i = 0; i < nets->size(); ++i) {
                const auto& net = (*nets)[i];
                if (net.srcId == nodeId || net.dstId == nodeId) {
                    routeCache.invalidateNet((int)i);
                }
            }
        };
        invalidateByNodeId(state.nodes[idxA].id);
        if (action == 0 && idxA != idxB) invalidateByNodeId(state.nodes[idxB].id);
    }

    int newOverlapA = calcLocalOverlapForNode(state.nodes[idxA], idxA);
    int newOOBA = grid ? grid->calcOutOfBoundsPenalty(state.nodes[idxA]) : 0;
    
    int newOverlapB = 0, newOOBB = 0;
    if (action == 0 && idxA != idxB) {
        newOverlapB = calcLocalOverlapForNode(state.nodes[idxB], idxB);
        newOOBB = grid ? grid->calcOutOfBoundsPenalty(state.nodes[idxB]) : 0;
        int oldABOverlap = oldNodeA.overlapArea(oldNodeB);
        int newABOverlap = state.nodes[idxA].overlapArea(state.nodes[idxB]);
        oldOverlapA -= oldABOverlap;
        newOverlapA -= newABOverlap;
    }

    int nextOverlap = state.curOverlap - oldOverlapA + newOverlapA - oldOverlapB + newOverlapB;
    int nextOOB = state.curOOB - oldOOBA + newOOBA - oldOOBB + newOOBB;
    
    // Wire length and Routing are still bottleneck O(N) or worse
    // Use thread-local portCache from state to avoid data races in MT mode
    int nextWireLen = (config.useSimplifiedWireLength || T > config.routingEvaluationTemp)
        ? calcSimplifiedWireLength(state.nodes)
        : calcWireLength(state.nodes, &state.portCache);
    
    int nextPower = calcPowerPenalty(state.nodes);
    
    int nextUnrouted; int nextBends, nextIntersects;
    if (T > config.routingEvaluationTemp) {
        nextUnrouted = estimateUnroutableNets(state.nodes);
        nextBends = 0;
        nextIntersects = 0;
    } else {
        std::vector<int> changedNodeIds;
        changedNodeIds.push_back(state.nodes[idxA].id);
        if (action == 0 && idxA != idxB) changedNodeIds.push_back(state.nodes[idxB].id);
        std::vector<RoutedNet> routes;
        if (routeCacheOverride != nullptr) {
            routes = Router::routeAll(state.nodes, *nets, grid->width, grid->height,
                                      static_cast<float>(config.zeta),
                                      static_cast<float>(config.eta),
                                      config.enableDynamicPorts,
                                      routeCacheOverride);
        } else {
            routes = evaluateRoutesIncremental(state.nodes, changedNodeIds);
        }
        nextUnrouted = (int)nets->size();
        nextBends = 0;
        nextIntersects = 0;
        for (const auto& r : routes) {
            if (r.success) {
                nextUnrouted--;
                nextBends += r.bends;
                nextIntersects += r.intersections;
            }
        }
    }

    int64_t nextEnergy = (int64_t)config.alpha * nextWireLen + 
                         (int64_t)config.beta * nextOverlap + 
                         (int64_t)config.gamma * nextOOB + 
                         (int64_t)config.epsilon * nextUnrouted + 
                         (int64_t)config.zeta * nextBends + 
                         (int64_t)config.eta * nextIntersects +
                         (int64_t)config.theta * nextPower;

    int64_t deltaE = nextEnergy - state.energy;
    std::uniform_real_distribution<float> prob(0.0f, 1.0f);
    
    // Track whether routing was estimated or computed
    const bool routingWasEstimated = (T > config.routingEvaluationTemp);

    bool accepted = false;
    if (deltaE <= 0 || prob(localRng) < std::exp(-deltaE / (T * PENALTY_SCALE))) {
        accepted = true;
        state.energy = nextEnergy;
        state.curOverlap = nextOverlap;
        state.curOOB = nextOOB;
        state.curWireLen = nextWireLen;
        state.curUnrouted = nextUnrouted;
        state.curBends = nextBends;
        state.curIntersections = nextIntersects;
        state.curPowerPenalty = nextPower;
        state.routingIsEstimated = routingWasEstimated;
        
        DEBUG_LOG("SA", "Iter " << iterationCount.load() << " | Action: " << actionName 
                  << " | ΔE: " << deltaE << " | ACCEPTED | E: " << nextEnergy 
                  << " | T: " << T);
    } else {
        state.nodes[idxA] = oldNodeA;
        if (action == 0 && idxA != idxB) state.nodes[idxB] = oldNodeB;
        
        DEBUG_LOG("SA", "Iter " << iterationCount.load() << " | Action: " << actionName 
                  << " | ΔE: " << deltaE << " | REJECTED | T: " << T);
    }
}

void CompactorSA::undoPerturb(int nodeIdx, int oldX, int oldY, int oldRot) {
    if (nodeIdx >= 0 && nodeIdx < (int)currentState.nodes.size()) {
        currentState.nodes[nodeIdx].x = oldX;
        currentState.nodes[nodeIdx].y = oldY;
        currentState.nodes[nodeIdx].rotation = oldRot;
        currentState.nodes[nodeIdx].invalidatePortCache();
    }
}
void CompactorSA::syncPull(ThreadState& local, float& outT) {
    std::shared_lock<std::shared_mutex> lock(stateMutex);
    // If global state is significantly better than local, pull it
    if (currentState.energy < local.energy - 1) {
        local.copyFrom(currentState);
    }
    // Synchronize temperature
    outT = temperature;
}

void CompactorSA::syncPush(const ThreadState& local, float localT) {
    std::unique_lock<std::shared_mutex> lock(stateMutex);
    
    // Always track the coolest (most advanced) temperature among workers
    if (localT < this->temperature) {
        this->temperature = localT;
    }

    // Only update if local state is better than current global state
    if (local.energy < currentState.energy) {
        currentState.copyFrom(local);

        // Use shared helper to update bestState (same logic as ST-SA's perturbRandom)
        OptimizerHelpers::tryUpdateBestState(*this, local);
    }
}

std::vector<RoutedNet> CompactorSA::evaluateRoutesIncremental(const std::vector<FacilityNode>& nodesToRoute,
                                                              const std::vector<int>& changedNodeIds) const {
    if (changedNodeIds.empty()) return evaluateRoutes(nodesToRoute);

    std::unordered_set<int> changed(changedNodeIds.begin(), changedNodeIds.end());
    std::unordered_set<int> affectedNets;
    for (size_t i = 0; i < nets->size(); ++i) {
        const auto& net = (*nets)[i];
        if (changed.count(net.srcId) || changed.count(net.dstId)) {
            affectedNets.insert((int)i);
        }
    }

    std::lock_guard<std::mutex> lock(routeCacheMutex);
    for (int netIdx : affectedNets) {
        routeCache.invalidateNet(netIdx);
    }

    routeBuffer = Router::routeAll(nodesToRoute, *nets, grid->width, grid->height,
                                   static_cast<float>(config.zeta),
                                   static_cast<float>(config.eta),
                                   config.enableDynamicPorts,
                                   &routeCache);
    return routeBuffer;
}

// --- Delta Calculation Helpers ---
// Stub implementations - will be optimized in separate tasks

CompactorSA::Delta CompactorSA::calcWireLengthDelta(int nodeIdx, const FacilityNode& oldNode) const {
    Delta d;
    if (nodeIdx < 0 || nodeIdx >= (int)currentState.nodes.size()) return d;
    const FacilityNode& newNode = currentState.nodes[nodeIdx];
    for (const auto& netP : mappedNetIndices) {
        if (netP.first != nodeIdx && netP.second != nodeIdx) continue;
        int otherIdx = (netP.first == nodeIdx) ? netP.second : netP.first;
        const auto& other = currentState.nodes[otherIdx];
        int oldDist = std::abs(oldNode.x - other.x) + std::abs(oldNode.y - other.y);
        int newDist = std::abs(newNode.x - other.x) + std::abs(newNode.y - other.y);
        d.wireLen += (newDist - oldDist);
    }
    return d;
}

CompactorSA::Delta CompactorSA::calcPowerPenaltyDelta(int nodeIdx, const FacilityNode& oldNode) const {
    Delta d;
    if (nodeIdx < 0 || nodeIdx >= (int)currentState.nodes.size()) return d;
    const FacilityNode& newNode = currentState.nodes[nodeIdx];
    if (oldNode.typeId == PYLON_ID || newNode.typeId == PYLON_ID) return d;
    const auto* ft = GameData::instance().getFacilityType(newNode.typeId);
    if (!ft || ft->powerConsumption <= 0) return d;

    auto isPowered = [&](const FacilityNode& node) {
        for (const auto& p : currentState.nodes) {
            if (p.typeId != PYLON_ID) continue;
            FacilityNode rangeNode;
            rangeNode.x = p.x - (int)PYLON_RANGE + 1;
            rangeNode.y = p.y - (int)PYLON_RANGE + 1;
            rangeNode.baseW = p.getW() + 2 * ((int)PYLON_RANGE - 1);
            rangeNode.baseH = p.getH() + 2 * ((int)PYLON_RANGE - 1);
            rangeNode.rotation = 0;
            if (node.overlapArea(rangeNode) > 0) return true;
        }
        return false;
    };

    bool wasPowered = isPowered(oldNode);
    bool nowPowered = isPowered(newNode);
    if (wasPowered && !nowPowered) d.power += 1;
    else if (!wasPowered && nowPowered) d.power -= 1;
    return d;
}

int CompactorSA::estimateUnroutableNets(const std::vector<FacilityNode>& nodes) const {
    int unroutable = 0;
    for (const auto& netP : mappedNetIndices) {
        const auto& a = nodes[netP.first];
        const auto& b = nodes[netP.second];
        int d = std::abs(a.x - b.x) + std::abs(a.y - b.y);
        if (d > (grid->width + grid->height)) {
            unroutable++;
        }
    }
    return unroutable;
}

#ifdef DEBUG_OUTPUT
bool CompactorSA::LayoutState::validateState(const CompactorSA& optimizer) const {
    // Recalculate all metrics from scratch and compare with tracked state
    int expectedWireLen = optimizer.calcWireLength();
    int expectedOverlap = optimizer.calcOverlapArea();
    int expectedOOB = optimizer.grid ? optimizer.grid->calcOutOfBoundsPenalty(nodes) : 0;
    int expectedPower = optimizer.calcPowerPenalty();
    
    int expectedUnrouted;
    int expectedBends, expectedIntersects;
    optimizer.recalculateNetMetrics(expectedUnrouted, expectedBends, expectedIntersects);
    
    // For integer metrics, exact match required (no tolerance needed)
    bool valid = true;
    if (curWireLen != expectedWireLen) {
        valid = false;
    }
    if (curOverlap != expectedOverlap) {
        valid = false;
    }
    if (curOOB != expectedOOB) {
        valid = false;
    }
    if (curPowerPenalty != expectedPower) {
        valid = false;
    }
    if (curUnrouted != expectedUnrouted) {
        valid = false;
    }
    if (curBends != expectedBends) {
        valid = false;
    }
    if (curIntersections != expectedIntersects) {
        valid = false;
    }
    
    return valid;
}
#endif
