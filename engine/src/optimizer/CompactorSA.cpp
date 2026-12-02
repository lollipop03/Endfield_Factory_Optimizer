/** 
 * @file CompactorSA.cpp - Simulated Annealing core optimization loop. 
 * MT-SA strategy adapted from: 
 * Vales et al. (2003), "A parallel optimization approach for controlling 
 * allele diversity in conservation schemes," Mathematical Biosciences.
 */
#include "optimizer/CompactorSA.h"
#include "core/Debug.h"
#include "optimizer/CompactorLP.h"
#include "optimizer/ConstraintGeometry.h"
#include "optimizer/Router.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <random>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace {
constexpr int kNoPortDistance = std::numeric_limits<int>::max();

void computeRouteMetrics(const std::vector<RoutedNet>& routes,
                         int totalNets,
                         int& outUnrouted,
                         int& outBends) {
    outUnrouted = 0;
    outBends = 0;

    for (const auto& route : routes) {
        if (route.success) {
            outBends += route.bends;
        } else {
            ++outUnrouted;
        }
    }

    if (static_cast<int>(routes.size()) < totalNets) {
        outUnrouted += totalNets - static_cast<int>(routes.size());
    }
    if (outUnrouted > totalNets) {
        outUnrouted = totalNets;
    }
}
} // namespace

void CompactorSA::init(const std::vector<FacilityNode>& nodes,
                       const std::vector<LogicNet>& nets,
                       FixedOutlineGrid& grid,
                       const IOLineConfig* ioCfg) {
    DEBUG_LOG("SA", "Initializing optimizer with " << nodes.size() << " nodes, " << nets.size() << " nets");
    DEBUG_LOG("SA", "Grid dimensions: " << grid.width << "x" << grid.height);

    currentState.nodes = nodes;
    this->nets = &nets;
    this->grid = &grid;
    ioLineConfig = ioCfg;

    mappedNetIndices_.clear();
    mappedNetTransports_.clear();
    nodeIdxToNets_.assign(currentState.nodes.size(), {});
    for (size_t netIdx = 0; netIdx < nets.size(); ++netIdx) {
        const auto& net = nets[netIdx];
        int s = -1, d = -1;
        for (size_t i = 0; i < currentState.nodes.size(); i++) {
            if (currentState.nodes[i].id == net.srcId) s = static_cast<int>(i);
            if (currentState.nodes[i].id == net.dstId) d = static_cast<int>(i);
        }
        if (s != -1 && d != -1) {
            mappedNetIndices_.push_back({s, d});
            mappedNetTransports_.push_back(net.transport);
            nodeIdxToNets_[s].push_back(static_cast<int>(netIdx));
            if (d != s) {
                nodeIdxToNets_[d].push_back(static_cast<int>(netIdx));
            }
        }
    }

    initialState_ = currentState.nodes;
    portCache_.clear();
    {
        std::lock_guard<std::mutex> lock(routeCacheMutex_);
        routeCache_.clear();
    }
    refreshState();

    DEBUG_LOG("SA", "Initial state energy: " << currentState.energy);
    DEBUG_LOG("SA", "  Overlap: " << currentState.curOverlap
              << " | OOB: " << currentState.curOOB
              << " | Unrouted: " << currentState.curUnrouted);

    bestState.clear();
    bestValidState.clear();
    iterationCount = 0;
    temperature = config.initialTemp;
    isRunning = false;
    lastLPAttemptIter_ = -1000000;
    lastLPAttemptSignature_ = 0;
}

void CompactorSA::getLatestNodes(std::vector<FacilityNode>& outNodes) const {
    std::shared_lock<std::shared_mutex> lock(stateMutex_);
    outNodes = currentState.nodes;
}

void CompactorSA::getLatestState(std::vector<FacilityNode>& outNodes, std::vector<RoutedNet>& outRouting) const {
    std::shared_lock<std::shared_mutex> lock(stateMutex_);
    outNodes = currentState.nodes;
    outRouting = currentState.routing;
}

CompactorSA::StatsSnapshot CompactorSA::getStatsSnapshot() const {
    std::shared_lock<std::shared_mutex> lock(stateMutex_);
    StatsSnapshot snap;
    snap.temperature = temperature;
    snap.energy = currentState.energy;
    snap.hasBest = !bestState.nodes.empty();
    snap.bestEnergy = snap.hasBest ? bestState.energy : std::numeric_limits<int64_t>::max();
    snap.hasBestValid = !bestValidState.nodes.empty() && bestValidState.isValid();
    snap.bestValidGridW = bestValidState.gridW;
    snap.bestValidGridH = bestValidState.gridH;
    snap.gridW = grid ? grid->width : currentState.gridW;
    snap.gridH = grid ? grid->height : currentState.gridH;
    snap.isValid = currentState.isValid();
    snap.wireLen = currentState.curWireLen;
    snap.overlap = currentState.curOverlap;
    snap.oob = currentState.curOOB;
    snap.unrouted = currentState.curUnrouted;
    snap.bends = currentState.curBends;
    snap.powerPenalty = currentState.curPowerPenalty;
    snap.ioLinePenalty = currentState.curIOLinePenalty;
    return snap;
}

void CompactorSA::prepareParallelRun() {
    std::unique_lock<std::shared_mutex> lock(stateMutex_);
    temperature = config.initialTemp;
    iterationCount.store(0, std::memory_order_relaxed);
    lastLPAttemptIter_ = -1000000;
    lastLPAttemptSignature_ = 0;
    refreshStateUnlocked();
    snapshotState = currentState.nodes;
    updateBestStatesUnlocked(currentState);
}

void CompactorSA::start() {
    DEBUG_LOG("SA", "Starting optimization");
    DEBUG_LOG("SA", "Temperature: " << config.initialTemp << " | Cooling: " << config.coolingRate);
    
    isRunning = true;
    iterationCount = 0;
    lastLPAttemptIter_ = -1000000;
    lastLPAttemptSignature_ = 0;
    
    // Don't clear if loaded from a saved layout (preserve user's work)
    if (bestState.nodes.empty()) bestState.clear();
    if (bestValidState.nodes.empty()) bestValidState.clear();

    // If no best state exists, save current
    refreshState();
    if (bestState.nodes.empty() || currentState.energy < bestState.energy) {
        bestState = currentState;
    }
    
    if (currentState.isValid()) {
        bool updateValid = bestValidState.nodes.empty();
        if (!updateValid) {
            int curArea = currentState.gridW * currentState.gridH;
            int bestArea = bestValidState.gridW * bestValidState.gridH;
            if (curArea < bestArea || (curArea == bestArea && currentState.energy < bestValidState.energy)) {
                updateValid = true;
            }
        }
        if (updateValid) {
            bestValidState = currentState;
            DEBUG_LOG("SA", "Initial state is valid, saved as best valid state (energy: " << currentState.energy << ")");
        }
    } else if (!bestValidState.nodes.empty()) {
        DEBUG_LOG("SA", "Preserving existing best valid state (energy: " << bestValidState.energy << ")");
    }

    snapshotState = currentState.nodes;
}

void CompactorSA::stop() {
    isRunning = false;
}

void CompactorSA::reset() {
    std::unique_lock<std::shared_mutex> lock(stateMutex_);
    isRunning = false;
    currentState.nodes = initialState_;
    temperature = config.initialTemp;
    iterationCount = 0;
    lastLPAttemptIter_ = -1000000;
    lastLPAttemptSignature_ = 0;
    
    refreshStateUnlocked();
    bestState.clear();
    bestValidState.clear();
    snapshotState.clear();
}

void CompactorSA::restoreSnapshot() {
    std::unique_lock<std::shared_mutex> lock(stateMutex_);
    isRunning = false;
    if (!snapshotState.empty()) {
        currentState.nodes = snapshotState;
        
        refreshStateUnlocked();
        iterationCount = 0;
    }
}

bool CompactorSA::hasBestValidState() const {
    std::shared_lock<std::shared_mutex> lock(stateMutex_);
    return !bestValidState.nodes.empty() && bestValidState.isValid();
}

int CompactorSA::calcWireLength() const {
    return calcWireLength(currentState.nodes);
}

int CompactorSA::calcWireLength(const std::vector<FacilityNode>& nodes, PortPairCache* cacheOverride) const {
    int total = 0;
    struct PortUseKey {
        int nodeId;
        int portIdx;
        bool isOutput;

        bool operator==(const PortUseKey& other) const noexcept {
            return nodeId == other.nodeId &&
                   portIdx == other.portIdx &&
                   isOutput == other.isOutput;
        }
    };

    struct PortUseKeyHash {
        std::size_t operator()(const PortUseKey& key) const noexcept {
            std::size_t h1 = std::hash<int>{}(key.nodeId);
            std::size_t h2 = std::hash<int>{}(key.portIdx);
            std::size_t h3 = std::hash<bool>{}(key.isOutput);
            return h1 ^ (h2 << 1) ^ (h3 << 2);
        }
    };

    std::unordered_set<PortUseKey, PortUseKeyHash> usedPorts;
    usedPorts.reserve(mappedNetIndices_.size() * 2 + 1);
    
    // Use thread-local cache if provided, otherwise use shared cache
    PortPairCache* cache = cacheOverride ? cacheOverride : &portCache_;

    for (size_t netIdx = 0; netIdx < mappedNetIndices_.size(); netIdx++) {
        const auto& netP = mappedNetIndices_[netIdx];
        const TransportKind netKind = (netIdx < mappedNetTransports_.size())
            ? mappedNetTransports_[netIdx]
            : TransportKind::Conveyor;
        if (netKind == TransportKind::UndergroundConduit) continue;
        const auto& a = nodes[netP.first];
        const auto& b = nodes[netP.second];

        const auto& aOuts = a.getWorldOutputs();
        const auto& bIns = b.getWorldInputs();

        int minDist = kNoPortDistance;
        int bestSrcIdx = -1, bestDstIdx = -1;
        auto isUsed = [&](int nodeId, int portIdx, bool isOutput) {
            return usedPorts.count(PortUseKey{nodeId, portIdx, isOutput}) != 0;
        };

        // Check cache first if both nodes haven't moved recently
        auto cacheIt = cache->bestPairs.find(netIdx);
        if (cacheIt != cache->bestPairs.end()) {
            int srcIdx = cacheIt->second.first;
            int dstIdx = cacheIt->second.second;

            // Validate cached indices are still valid and transport-compatible
            if (srcIdx >= 0 && srcIdx < (int)aOuts.size() &&
                dstIdx >= 0 && dstIdx < (int)bIns.size()) {
                const auto& po = aOuts[srcIdx];
                const auto& pi = bIns[dstIdx];

                if (po.kind == netKind && pi.kind == netKind &&
                    !isUsed(a.id, srcIdx, true) && !isUsed(b.id, dstIdx, false)) {
                    // Cache hit - use cached port pair
                    minDist = std::abs(po.x - pi.x) + std::abs(po.y - pi.y);
                    bestSrcIdx = srcIdx;
                    bestDstIdx = dstIdx;
                }
            }
        }

        // Cache miss or invalidated - do expensive O(P²) port matching
        if (minDist == kNoPortDistance) {
            for (size_t srcIdx = 0; srcIdx < aOuts.size(); srcIdx++) {
                const auto& po = aOuts[srcIdx];
                if (po.kind != netKind) continue;
                if (isUsed(a.id, (int)srcIdx, true)) continue;

                for (size_t dstIdx = 0; dstIdx < bIns.size(); dstIdx++) {
                    const auto& pi = bIns[dstIdx];
                    if (pi.kind != netKind) continue;
                    if (isUsed(b.id, (int)dstIdx, false)) continue;

                    int dist = std::abs(po.x - pi.x) + std::abs(po.y - pi.y);
                    if (dist < minDist) {
                        minDist = dist;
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
        if (minDist == kNoPortDistance) {
            minDist = std::abs(a.x - b.x) + std::abs(a.y - b.y);
        } else if (bestSrcIdx >= 0 && bestDstIdx >= 0) {
            usedPorts.insert(PortUseKey{a.id, bestSrcIdx, true});
            usedPorts.insert(PortUseKey{b.id, bestDstIdx, false});
        }
        total += minDist;
    }
    return total;
}

int CompactorSA::calcActiveWireLength(const std::vector<FacilityNode>& nodes,
                                      PortPairCache* cacheOverride,
                                      bool bypassPortCache) const {
    if (config.useSimplifiedWireLength) {
        return calcSimplifiedWireLength(nodes);
    }
    if (bypassPortCache) {
        PortPairCache scratch;
        return calcWireLength(nodes, &scratch);
    }
    return calcWireLength(nodes, cacheOverride);
}

int CompactorSA::calcSimplifiedWireLength(const std::vector<FacilityNode>& nodes) const {
    int total = 0;
    for (size_t netIdx = 0; netIdx < mappedNetIndices_.size(); ++netIdx) {
        if (netIdx < mappedNetTransports_.size() &&
            mappedNetTransports_[netIdx] == TransportKind::UndergroundConduit) {
            continue;
        }
        const auto& netP = mappedNetIndices_[netIdx];
        const auto& a = nodes[netP.first];
        const auto& b = nodes[netP.second];
        total += std::abs(a.x - b.x) + std::abs(a.y - b.y);
    }
    return total;
}

int CompactorSA::calcOverlapArea() const {
    auto floorDiv = [](int value, int divisor) {
        if (value >= 0) return value / divisor;
        return -(((-value) + divisor - 1) / divisor);
    };

    constexpr int kCellSize = 8;
    auto key = [](int bx, int by) -> uint64_t {
        return (static_cast<uint64_t>(static_cast<uint32_t>(bx)) << 32) |
               static_cast<uint64_t>(static_cast<uint32_t>(by));
    };

    std::unordered_map<uint64_t, std::vector<int>> buckets;
    buckets.reserve(currentState.nodes.size() * 2 + 1);

    for (int i = 0; i < (int)currentState.nodes.size(); ++i) {
        const auto& n = currentState.nodes[i];
        int x0 = floorDiv(n.x, kCellSize);
        int y0 = floorDiv(n.y, kCellSize);
        int x1 = floorDiv(n.x + n.getW(), kCellSize);
        int y1 = floorDiv(n.y + n.getH(), kCellSize);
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

int CompactorSA::calcPowerPenalty() const {
    return calcPowerPenalty(currentState.nodes);
}

int CompactorSA::calcPowerPenalty(const std::vector<FacilityNode>& nodes) const {
    return OptimizerGeometry::calcPowerPenalty(nodes, ioLineConfig);
}

int CompactorSA::calcIOLinePenalty() const {
    return calcIOLinePenalty(currentState.nodes);
}

int CompactorSA::calcIOLinePenalty(const std::vector<FacilityNode>& nodes) const {
    return calcIOLinePenalty(nodes, grid ? grid->width : -1, grid ? grid->height : -1);
}

int CompactorSA::calcIOLinePenalty(const std::vector<FacilityNode>& nodes, int gridW, int gridH) const {
    return OptimizerGeometry::calcIOLinePenalty(nodes, ioLineConfig, nets, gridW, gridH);
}

std::vector<RoutedNet> CompactorSA::evaluateRoutes(const std::vector<FacilityNode>& nodesToRoute,
                                                   RouterWorkspace* workspace) const {
    std::lock_guard<std::mutex> lock(routeCacheMutex_);
    RouterWorkspace* ws = workspace ? workspace : &sharedRouterWorkspace_;
    // Always use exact uncached routing for state refreshes/syncs to avoid stale-detour drift.
    return Router::routeAll(nodesToRoute, *nets, grid->width, grid->height,
                            static_cast<float>(config.zeta),
                            config.enableDynamicPorts,
                            nullptr,
                            ws);
}

void CompactorSA::recalculateNetMetrics(int& outUnrouted, int& outBends) const {
    outUnrouted = nets ? (int)nets->size() : 0;
    outBends = 0;
    if (grid && nets && config.epsilon > 0) {
        auto routes = evaluateRoutes(currentState.nodes);
        computeRouteMetrics(routes, static_cast<int>(nets->size()), outUnrouted, outBends);
    }
}

void CompactorSA::syncState(const std::vector<FacilityNode>& externalNodes, const std::vector<RoutedNet>& routedNets) {
    std::unique_lock<std::shared_mutex> lock(stateMutex_);
    currentState.nodes = externalNodes;
    currentState.routing = routedNets;
    
    // Basic stats from nodes - all return int now
    portCache_.clear();
    currentState.curWireLen = calcActiveWireLength(currentState.nodes);
    currentState.curOverlap = calcOverlapArea();
    currentState.curOOB = grid ? grid->calcOutOfBoundsPenalty(currentState.nodes, ioLineConfig) : 0;
    currentState.curPowerPenalty = calcPowerPenalty();
    currentState.curIOLinePenalty = calcIOLinePenalty();
    currentState.gridW = grid ? grid->width : -1;
    currentState.gridH = grid ? grid->height : -1;

    // Routing stats
    if (!routedNets.empty()) {
        computeRouteMetrics(routedNets,
                            static_cast<int>(nets->size()),
                            currentState.curUnrouted,
                            currentState.curBends);
    } else {
        recalculateNetMetrics(currentState.curUnrouted, currentState.curBends);
    }

    currentState.energy = (int64_t)config.alpha * currentState.curWireLen + 
                          (int64_t)config.beta * currentState.curOverlap + 
                          (int64_t)config.gamma * currentState.curOOB + 
                          (int64_t)config.epsilon * currentState.curUnrouted + 
                          (int64_t)config.zeta * currentState.curBends + 
                          (int64_t)config.theta * currentState.curPowerPenalty +
                          (int64_t)config.iota * currentState.curIOLinePenalty;
    stWorkerSynced_ = false;
}

void CompactorSA::setGridDimensionsThreadSafe(int width, int height, bool reheatIfValid) {
    std::unique_lock<std::shared_mutex> lock(stateMutex_);
    if (!grid) return;
    grid->width = width;
    grid->height = height;
    currentState.gridW = grid->width;
    currentState.gridH = grid->height;
    stWorkerSynced_ = false;
    if (reheatIfValid && currentState.isValid()) {
        temperature = std::max(temperature * 2.0f, config.initialTemp);
    }
}

void CompactorSA::updateBestStatesUnlocked(const LayoutState& candidate) {
    if (bestState.nodes.empty() || candidate.energy < bestState.energy) {
        bestState = candidate;
    }

    if (candidate.isValid()) {
        bool updateValid = bestValidState.nodes.empty();
        if (!updateValid) {
            const int curArea = candidate.gridW * candidate.gridH;
            const int bestArea = bestValidState.gridW * bestValidState.gridH;
            if (curArea < bestArea || (curArea == bestArea && candidate.energy < bestValidState.energy)) {
                updateValid = true;
            }
        }
        if (updateValid) {
            bestValidState = candidate;
        }
    }
}

bool CompactorSA::tryAutoShrinkStepLocked(int minGridSize, int alternationPeriod) {
    std::unique_lock<std::shared_mutex> lock(stateMutex_);
    if (!grid) return false;

    minGridSize = std::max(minGridSize, 1);
    alternationPeriod = std::max(alternationPeriod, 1);
    if (!currentState.isValid()) return false;

    const bool canShrinkW = grid->width > minGridSize;
    const bool canShrinkH = grid->height > minGridSize;
    if (!canShrinkW && !canShrinkH) return false;

    const int originalW = grid->width;
    const int originalH = grid->height;
    const LayoutState originalState = currentState;
    const int iter = std::max(0, iterationCount.load());
    const bool preferWidth = ((iter / alternationPeriod) % 2) == 0;

    auto tryAxis = [&](bool shrinkWidth) {
        if ((shrinkWidth && !canShrinkW) || (!shrinkWidth && !canShrinkH)) return false;
        currentState.nodes = originalState.nodes;
        grid->width = shrinkWidth ? (originalW - 1) : originalW;
        grid->height = shrinkWidth ? originalH : (originalH - 1);
        currentState.gridW = grid->width;
        currentState.gridH = grid->height;

        // Keep East/South exterior Wolong fluid extractors flush against the shrinking grid edge.
        if (ioLineConfig && ioLineConfig->isWolong()) {
            for (auto& n : currentState.nodes) {
                if (!isExternalFluidExtractorType(n.typeId)) continue;
                if (shrinkWidth && n.x == originalW) {
                    n.x = grid->width;
                    n.invalidatePortCache();
                } else if (!shrinkWidth && n.y == originalH) {
                    n.y = grid->height;
                    n.invalidatePortCache();
                }
            }
        }

        refreshStateUnlocked();
        if (!currentState.isValid()) return false;

        updateBestStatesUnlocked(currentState);
        return true;
    };

    if (tryAxis(preferWidth)) return true;
    if (tryAxis(!preferWidth)) return true;

    grid->width = originalW;
    grid->height = originalH;
    currentState = originalState;
    return false;
}

bool CompactorSA::tryLPCompactionStep(bool allowShrinkGrid, int minGridSize, int cooldownIterations) {
    std::vector<FacilityNode> snapNodes;
    std::vector<RoutedNet> snapRoutes;
    int snapGridW = -1;
    int snapGridH = -1;
    int curIter = 0;
    uint64_t sig = 0;
    const IOLineConfig* snapIO = nullptr;
    const std::vector<LogicNet>* snapNets = nullptr;
    SAConfig snapCfg;

    {
        std::shared_lock<std::shared_mutex> lock(stateMutex_);
        if (!grid || !nets || currentState.nodes.empty() || !currentState.isValid()) {
            return false;
        }
        curIter = std::max(0, iterationCount.load(std::memory_order_relaxed));
        cooldownIterations = std::max(1, cooldownIterations);
        if (curIter - lastLPAttemptIter_ < cooldownIterations) {
            return false;
        }

        // FNV-1a signature over grid + poses skips identical stalled layouts with zero LP work.
        sig = 14695981039346656037ull;
        auto mix = [&](uint64_t v) {
            sig ^= v;
            sig *= 1099511628211ull;
        };
        mix(static_cast<uint64_t>(grid->width));
        mix(static_cast<uint64_t>(grid->height));
        for (const auto& n : currentState.nodes) {
            mix(static_cast<uint64_t>(static_cast<uint32_t>(n.x)));
            mix(static_cast<uint64_t>(static_cast<uint32_t>(n.y)));
            mix(static_cast<uint64_t>(static_cast<uint32_t>(n.rotation)));
        }
        if (sig == lastLPAttemptSignature_) {
            return false;
        }

        snapNodes = currentState.nodes;
        snapRoutes = currentState.routing;
        snapGridW = grid->width;
        snapGridH = grid->height;
        snapIO = ioLineConfig;
        snapNets = nets;
        snapCfg = config;
    }

    {
        std::unique_lock<std::shared_mutex> lock(stateMutex_);
        lastLPAttemptIter_ = curIter;
        lastLPAttemptSignature_ = sig;
    }

    CompactorLP::Options opts;
    opts.initialRoutes = &snapRoutes;
    opts.ioLineConfig = snapIO;
    opts.gridW = snapGridW;
    opts.gridH = snapGridH;
    opts.minGridSize = std::max(1, minGridSize);
    opts.allowShrinkGrid = allowShrinkGrid;
    opts.bendWeight = static_cast<float>(snapCfg.zeta);
    opts.enableDynamicPorts = snapCfg.enableDynamicPorts;
    opts.alpha = snapCfg.alpha;
    opts.zeta = snapCfg.zeta;
    opts.startWithX = ((curIter / std::max(1, cooldownIterations)) % 2) == 0;
    opts.mode = CompactorLP::Mode::FastInProgress;

    const auto lpRes = CompactorLP::compact(snapNodes, *snapNets, opts);
    if (!lpRes.improved || !lpRes.valid) {
        return false;
    }

    std::unique_lock<std::shared_mutex> lock(stateMutex_);
    if (!grid || !nets || currentState.nodes.size() != snapNodes.size()) {
        return false;
    }

    int newUnrouted = 0;
    int newBends = 0;
    computeRouteMetrics(lpRes.routes, static_cast<int>(nets->size()), newUnrouted, newBends);
    if (newUnrouted != 0) {
        return false;
    }

    portCache_.clear();
    const int newWireLen = calcActiveWireLength(snapNodes);
    const int64_t newEnergy = static_cast<int64_t>(config.alpha) * newWireLen +
                              static_cast<int64_t>(config.zeta) * newBends;

    const int curArea = grid->width * grid->height;
    const int newArea = lpRes.gridW * lpRes.gridH;
    if (currentState.isValid() &&
        (newArea > curArea || (newArea == curArea && newEnergy >= currentState.energy))) {
        return false;
    }

    grid->width = lpRes.gridW;
    grid->height = lpRes.gridH;

    currentState.nodes = std::move(snapNodes);
    currentState.routing = lpRes.routes;
    currentState.gridW = grid->width;
    currentState.gridH = grid->height;
    currentState.curWireLen = newWireLen;
    currentState.curOverlap = 0;
    currentState.curOOB = 0;
    currentState.curPowerPenalty = 0;
    currentState.curIOLinePenalty = 0;
    currentState.curUnrouted = 0;
    currentState.curBends = newBends;
    currentState.energy = newEnergy;

    {
        std::lock_guard<std::mutex> cacheLock(routeCacheMutex_);
        routeCache_.clear();
    }

    updateBestStatesUnlocked(currentState);
    stWorkerSynced_ = false;
    return true;
}

void CompactorSA::refreshStateUnlocked() {
    stWorkerSynced_ = false;
    portCache_.clear();
    currentState.curWireLen = calcActiveWireLength(currentState.nodes);
    currentState.curOverlap = calcOverlapArea();
    currentState.curOOB = grid ? grid->calcOutOfBoundsPenalty(currentState.nodes, ioLineConfig) : 0;
    currentState.curPowerPenalty = calcPowerPenalty();
    currentState.curIOLinePenalty = calcIOLinePenalty();
    currentState.gridW = grid ? grid->width : -1;
    currentState.gridH = grid ? grid->height : -1;
    
    if (grid && nets && config.epsilon > 0) {
        currentState.routing = evaluateRoutes(currentState.nodes);
        computeRouteMetrics(currentState.routing,
                            static_cast<int>(nets->size()),
                            currentState.curUnrouted,
                            currentState.curBends);
    } else {
        currentState.routing.clear();
        currentState.curUnrouted = nets ? (int)nets->size() : 0;
        currentState.curBends = 0;
    }
    
    currentState.energy = (int64_t)config.alpha * currentState.curWireLen + 
                          (int64_t)config.beta * currentState.curOverlap + 
                          (int64_t)config.gamma * currentState.curOOB + 
                          (int64_t)config.epsilon * currentState.curUnrouted + 
                          (int64_t)config.zeta * currentState.curBends + 
                          (int64_t)config.theta * currentState.curPowerPenalty +
                          (int64_t)config.iota * currentState.curIOLinePenalty;
}

void CompactorSA::refreshState() {
    std::unique_lock<std::shared_mutex> lock(stateMutex_);
    refreshStateUnlocked();
}

void CompactorSA::runBatch(int stepsPerFrame) {
    if (!isRunning || !nets || !grid) return;
    if (temperature < config.minTemperature) {
        stopAndRestoreBest();
        return;
    }

    int n = (int)currentState.nodes.size();
    if (n == 0) return;

    if (!stWorkerSynced_) {
        std::shared_lock<std::shared_mutex> lock(stateMutex_);
        stWorkerState_.copyFrom(currentState);
        stWorkerState_.portCache.clear();
        stWorkerSynced_ = true;
    }

    const auto sliceStart = std::chrono::steady_clock::now();
    constexpr auto kMaxSlice = std::chrono::milliseconds(12);
    bool anyAccepted = false;

    for (int step = 0; step < stepsPerFrame; step++) {
        const bool accepted = perturbLocal(stWorkerState_, temperature, rng_, nullptr, /*syncRoutingOut=*/false);
        if (accepted) {
            anyAccepted = true;
            // Sync routing & update best states immediately only when improving best/valid records.
            const bool mightImproveBest = bestState.nodes.empty() || stWorkerState_.energy < bestState.energy;
            const bool mightImproveValid = stWorkerState_.isValid() &&
                (bestValidState.nodes.empty() ||
                 (stWorkerState_.gridW * stWorkerState_.gridH) < (bestValidState.gridW * bestValidState.gridH) ||
                 ((stWorkerState_.gridW * stWorkerState_.gridH) == (bestValidState.gridW * bestValidState.gridH) &&
                  stWorkerState_.energy < bestValidState.energy));
            if (mightImproveBest || mightImproveValid) {
                if (stWorkerState_.incRouter.isInitialized()) {
                    stWorkerState_.routing = stWorkerState_.incRouter.routes();
                }
                std::unique_lock<std::shared_mutex> lock(stateMutex_);
                updateBestStatesUnlocked(stWorkerState_);
            }
        }
        temperature *= config.coolingRate;
        iterationCount++;

        if (temperature < config.minTemperature) {
            if (anyAccepted) {
                if (stWorkerState_.incRouter.isInitialized()) {
                    stWorkerState_.routing = stWorkerState_.incRouter.routes();
                }
                std::unique_lock<std::shared_mutex> lock(stateMutex_);
                currentState.copyFrom(stWorkerState_);
                updateBestStatesUnlocked(currentState);
                anyAccepted = false;
            }
            stopAndRestoreBest();
            break;
        }

        // Keep GUI responsive by avoiding long single-frame SA batches.
        if ((step & 15) == 15 && (std::chrono::steady_clock::now() - sliceStart) >= kMaxSlice) {
            break;
        }
    }

    if (anyAccepted) {
        if (stWorkerState_.incRouter.isInitialized()) {
            stWorkerState_.routing = stWorkerState_.incRouter.routes();
        }
        std::unique_lock<std::shared_mutex> lock(stateMutex_);
        currentState.copyFrom(stWorkerState_);
        updateBestStatesUnlocked(currentState);
    }
}

void CompactorSA::stopAndRestoreBest() {
    std::unique_lock<std::shared_mutex> lock(stateMutex_);
    if (!bestValidState.nodes.empty() && bestValidState.isValid()) {
        DEBUG_LOG("SA", "RESTORING BEST VALID STATE | Energy: " << bestValidState.energy 
                  << " | Nodes: " << bestValidState.nodes.size()
                  << " | Routing: " << bestValidState.routing.size()
                  << " | Grid: " << bestValidState.gridW << "x" << bestValidState.gridH);
        currentState = bestValidState;
        if (grid && bestValidState.gridW > 0 && bestValidState.gridH > 0) {
            grid->width = bestValidState.gridW;
            grid->height = bestValidState.gridH;
        }
    } else if (!bestState.nodes.empty()) {
        DEBUG_LOG("SA", "No valid state found. Restoring BEST STATE | Energy: " << bestState.energy);
        currentState = bestState;
        if (grid && bestState.gridW > 0 && bestState.gridH > 0) {
            grid->width = bestState.gridW;
            grid->height = bestState.gridH;
        }
    } else {
        DEBUG_LOG("SA", "WARNING: No best state found during optimization - keeping current state");
    }
    isRunning = false;
    stWorkerSynced_ = false;
}

void CompactorSA::perturbRandom() {
    if (!stWorkerSynced_) {
        std::shared_lock<std::shared_mutex> lock(stateMutex_);
        stWorkerState_.copyFrom(currentState);
        stWorkerState_.portCache.clear();
        stWorkerSynced_ = true;
    }

    const bool accepted = perturbLocal(stWorkerState_, temperature, rng_);
    if (accepted) {
        std::unique_lock<std::shared_mutex> lock(stateMutex_);
        currentState.copyFrom(stWorkerState_);
        updateBestStatesUnlocked(currentState);
    }
}

bool CompactorSA::perturbLocal(ThreadState& state, float T, std::mt19937& localRng,
                               RouteCache* routeCacheOverride,
                               bool syncRoutingOut) {
    int gridW = -1;
    int gridH = -1;
    {
        std::shared_lock<std::shared_mutex> gridReadLock(stateMutex_);
        if (grid) {
            gridW = grid->width;
            gridH = grid->height;
        }
    }
    const bool hasGrid = (gridW > 0 && gridH > 0);
    FixedOutlineGrid localGrid = hasGrid ? FixedOutlineGrid(gridW, gridH) : FixedOutlineGrid();

    const int n = (int)state.nodes.size();
    if (n == 0) return false;

    // Ensure worker's incremental router is synchronized with current pre-move layout state.
    RouterOptions routerOpts;
    routerOpts.bendWeight = static_cast<float>(config.zeta);
    routerOpts.enableDynamicPorts = config.enableDynamicPorts;
    const bool useIncRouter = hasGrid && nets && !nets->empty() && routeCacheOverride == nullptr;
    if (useIncRouter && !state.incRouter.matchesConfig(localGrid.width, localGrid.height,
                                                       state.nodes.size(), nets->size(),
                                                       routerOpts.bendWeight,
                                                       routerOpts.enableDynamicPorts)) {
        if (state.routing.size() == nets->size() &&
            state.gridW == localGrid.width && state.gridH == localGrid.height) {
            state.incRouter.syncFromRoutes(state.nodes, *nets, state.routing,
                                           localGrid.width, localGrid.height, routerOpts);
        } else {
            state.incRouter.rebuildFull(state.nodes, *nets, localGrid.width, localGrid.height,
                                        routerOpts, state.routerWorkspace);
            state.routing = state.incRouter.routes();
        }
    }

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
    
    int oldOverlapB = 0;
    if (action == 0 && idxA != idxB) {
        oldOverlapB = calcLocalOverlapForNode(oldNodeB, idxB);
    }

#ifdef DEBUG_OUTPUT
    const char* actionName = (action == 0) ? "SWAP" : (action == 1) ? "ROTATE" : "MOVE";
#endif
    
    switch (action) {
        case 0: {
            // Swap positions of two random nodes
            if (idxA != idxB) {
                std::swap(state.nodes[idxA].x, state.nodes[idxB].x);
                std::swap(state.nodes[idxA].y, state.nodes[idxB].y);
                state.nodes[idxA].invalidatePortCache();
                state.nodes[idxB].invalidatePortCache();
            } else return false;
            break;
        }
        case 1: {
            state.nodes[idxA].rotation = (state.nodes[idxA].rotation + 90) % 360;
            state.nodes[idxA].invalidatePortCache();
            break;
        }
        case 2: {
            std::uniform_int_distribution<int> xDist(-2, localGrid.width + 4);
            std::uniform_int_distribution<int> yDist(-2, localGrid.height + 4);

            if (ioLineConfig && isLoaderOrUnloaderType(state.nodes[idxA].typeId)) {
                std::vector<OptimizerGeometry::PoseCandidate> ioCandidates;
                std::unordered_set<int64_t> seen;
                seen.reserve(128);

                auto addCandidate = [&](int x, int y, int rot) {
                    const int w = (rot == 90 || rot == 270) ? state.nodes[idxA].baseH : state.nodes[idxA].baseW;
                    const int h = (rot == 90 || rot == 270) ? state.nodes[idxA].baseW : state.nodes[idxA].baseH;
                    if (localGrid.width > 0 && (x < 0 || x + w > localGrid.width)) return;
                    if (localGrid.height > 0 && (y < 0 || y + h > localGrid.height)) return;
                    const int64_t key = ((static_cast<int64_t>(x) & 0xFFFF) << 32) ^
                                        ((static_cast<int64_t>(y) & 0xFFFF) << 16) ^
                                        (static_cast<int64_t>(rot) & 0xFFFF);
                    if (seen.insert(key).second) {
                        ioCandidates.push_back({x, y, rot});
                    }
                };

                if (!ioLineConfig->isWolong()) {
                    const int longSide = std::max(state.nodes[idxA].baseW, state.nodes[idxA].baseH);
                    if (ioLineConfig->northLength() > 0) {
                        const int northRot = OptimizerGeometry::preferredValleyRotation(state.nodes[idxA], /*isNorth=*/true);
                        const int len = std::min(ioLineConfig->northLength(), localGrid.width);
                        const int maxX = len - longSide;
                        for (int x = 0; x <= maxX; ++x) {
                            addCandidate(x, 0, northRot);
                        }
                    }

                    if (ioLineConfig->westLength() > 0) {
                        const int westRot = OptimizerGeometry::preferredValleyRotation(state.nodes[idxA], /*isNorth=*/false);
                        const int len = std::min(ioLineConfig->westLength(), localGrid.height);
                        const int maxY = len - longSide;
                        for (int y = 0; y <= maxY; ++y) {
                            addCandidate(0, y, westRot);
                        }
                    }
                } else {
                    const auto wolongCandidates = OptimizerGeometry::collectWolongLoaderMoveCandidates(state.nodes[idxA], state.nodes);
                    for (const auto& p : wolongCandidates) {
                        addCandidate(p.x, p.y, p.rotation);
                    }
                }

                if (!ioCandidates.empty()) {
                    std::uniform_int_distribution<int> ioDist(0, static_cast<int>(ioCandidates.size()) - 1);
                    const auto selected = ioCandidates[ioDist(localRng)];
                    state.nodes[idxA].x = selected.x;
                    state.nodes[idxA].y = selected.y;
                    state.nodes[idxA].rotation = selected.rotation;
                } else {
                    state.nodes[idxA].x = xDist(localRng);
                    state.nodes[idxA].y = yDist(localRng);
                }
            } else if (ioLineConfig && ioLineConfig->isWolong() && isDepotBusSectionType(state.nodes[idxA].typeId)) {
                std::uniform_int_distribution<int> snapRoll(0, 3);
                const auto busCandidates = (snapRoll(localRng) != 0)
                    ? OptimizerGeometry::collectWolongBusSectionMoveCandidates(
                          state.nodes[idxA], state.nodes, localGrid.width, localGrid.height)
                    : std::vector<OptimizerGeometry::PoseCandidate>{};
                if (!busCandidates.empty()) {
                    std::uniform_int_distribution<int> busDist(0, static_cast<int>(busCandidates.size()) - 1);
                    const auto selected = busCandidates[busDist(localRng)];
                    state.nodes[idxA].x = selected.x;
                    state.nodes[idxA].y = selected.y;
                    state.nodes[idxA].rotation = selected.rotation;
                } else {
                    state.nodes[idxA].x = xDist(localRng);
                    state.nodes[idxA].y = yDist(localRng);
                }
            } else if (ioLineConfig && ioLineConfig->isWolong() && isExternalFluidExtractorType(state.nodes[idxA].typeId)) {
                const auto pumpCandidates = OptimizerGeometry::collectWolongWaterPumpMoveCandidates(
                    state.nodes[idxA], localGrid.width, localGrid.height, *ioLineConfig);
                if (!pumpCandidates.empty()) {
                    std::uniform_int_distribution<int> pumpDist(0, static_cast<int>(pumpCandidates.size()) - 1);
                    const auto selected = pumpCandidates[pumpDist(localRng)];
                    state.nodes[idxA].x = selected.x;
                    state.nodes[idxA].y = selected.y;
                    state.nodes[idxA].rotation = selected.rotation;
                } else {
                    state.nodes[idxA].x = xDist(localRng);
                    state.nodes[idxA].y = yDist(localRng);
                }
            } else {
                state.nodes[idxA].x = xDist(localRng);
                state.nodes[idxA].y = yDist(localRng);
            }
            state.nodes[idxA].invalidatePortCache();
            break;
        }
    }

    auto invalidatePortCacheForNodeIdx = [&](int nodeIdx) {
        if (config.useSimplifiedWireLength || nodeIdx < 0 ||
            nodeIdx >= static_cast<int>(nodeIdxToNets_.size())) {
            return;
        }
        // Invalidate nets attached to nodeIdx and any peer nets sharing their opposite endpoints.
        for (int netIdx : nodeIdxToNets_[nodeIdx]) {
            state.portCache.invalidateNet(netIdx);
            if (netIdx >= 0 && netIdx < static_cast<int>(mappedNetIndices_.size())) {
                const auto& endpoints = mappedNetIndices_[netIdx];
                const int peerIdx = (endpoints.first == nodeIdx) ? endpoints.second : endpoints.first;
                if (peerIdx >= 0 && peerIdx < static_cast<int>(nodeIdxToNets_.size())) {
                    for (int peerNet : nodeIdxToNets_[peerIdx]) {
                        state.portCache.invalidateNet(peerNet);
                    }
                }
            }
        }
    };

    invalidatePortCacheForNodeIdx(idxA);
    if (action == 0 && idxA != idxB) invalidatePortCacheForNodeIdx(idxB);

    int newOverlapA = calcLocalOverlapForNode(state.nodes[idxA], idxA);
    int newOverlapB = 0;
    
    if (action == 0 && idxA != idxB) {
        newOverlapB = calcLocalOverlapForNode(state.nodes[idxB], idxB);
        int oldABOverlap = oldNodeA.overlapArea(oldNodeB);
        int newABOverlap = state.nodes[idxA].overlapArea(state.nodes[idxB]);
        oldOverlapA -= oldABOverlap;
        newOverlapA -= newABOverlap;
    }

    int nextOverlap = state.curOverlap - oldOverlapA + newOverlapA - oldOverlapB + newOverlapB;
    int nextOOB = hasGrid ? localGrid.calcOutOfBoundsPenalty(state.nodes, ioLineConfig) : 0;
    
    // Use thread-local portCache from state to avoid data races in MT mode
    int nextWireLen = calcActiveWireLength(state.nodes, &state.portCache);
    
    int nextPower = calcPowerPenalty(state.nodes);
    int nextIOLine = calcIOLinePenalty(state.nodes, localGrid.width, localGrid.height);

    int nextUnrouted = 0;
    int nextBends = 0;
    std::vector<RoutedNet> fallbackRoutes;

    if (useIncRouter) {
        const int changedIndices[2] = {idxA, idxB};
        const FacilityNode oldNodes[2] = {oldNodeA, oldNodeB};
        const int changedCount = (action == 0 && idxA != idxB) ? 2 : 1;
        const bool allowFallback = (nextOverlap == 0 && nextOOB == 0);
        const auto incRes = state.incRouter.evaluateMove(state.nodes, *nets,
                                                         changedIndices, oldNodes, changedCount,
                                                         allowFallback, state.routerWorkspace);
        nextUnrouted = incRes.unrouted;
        nextBends = incRes.bends;
    } else if (hasGrid && nets && !nets->empty()) {
        std::vector<int> changedNodeIndices;
        changedNodeIndices.push_back(idxA);
        if (action == 0 && idxA != idxB) changedNodeIndices.push_back(idxB);

        if (routeCacheOverride != nullptr) {
            for (int nodeIdx : changedNodeIndices) {
                if (nodeIdx >= 0 && nodeIdx < static_cast<int>(nodeIdxToNets_.size())) {
                    for (int netIdx : nodeIdxToNets_[nodeIdx]) {
                        routeCacheOverride->invalidateNet(netIdx);
                    }
                }
            }
            fallbackRoutes = Router::routeAll(state.nodes, *nets, localGrid.width, localGrid.height,
                                              routerOpts, routeCacheOverride, &state.routerWorkspace);
        } else {
            fallbackRoutes = evaluateRoutesIncremental(state.nodes, localGrid.width, localGrid.height,
                                                       changedNodeIndices, &state.routerWorkspace);
        }
        computeRouteMetrics(fallbackRoutes, static_cast<int>(nets->size()), nextUnrouted, nextBends);
    }

    int64_t nextEnergy = (int64_t)config.alpha * nextWireLen + 
                         (int64_t)config.beta * nextOverlap + 
                         (int64_t)config.gamma * nextOOB + 
                         (int64_t)config.epsilon * nextUnrouted + 
                         (int64_t)config.zeta * nextBends + 
                         (int64_t)config.theta * nextPower +
                         (int64_t)config.iota * nextIOLine;

    int64_t deltaE = nextEnergy - state.energy;
    std::uniform_real_distribution<float> prob(0.0f, 1.0f);
    
    bool accepted = false;
    if (deltaE <= 0 || prob(localRng) < std::exp(-deltaE / (T * PENALTY_SCALE))) {
        accepted = true;
        if (useIncRouter) {
            state.incRouter.commitPendingMove();
            if (syncRoutingOut) {
                state.routing = state.incRouter.routes();
            }
        } else if (hasGrid && nets && !nets->empty()) {
            state.routing = std::move(fallbackRoutes);
        }
        state.energy = nextEnergy;
        state.curOverlap = nextOverlap;
        state.curOOB = nextOOB;
        state.curWireLen = nextWireLen;
        state.curUnrouted = nextUnrouted;
        state.curBends = nextBends;
        state.curPowerPenalty = nextPower;
        state.curIOLinePenalty = nextIOLine;
        state.gridW = hasGrid ? localGrid.width : -1;
        state.gridH = hasGrid ? localGrid.height : -1;
        
        DEBUG_LOG("SA", "Iter " << iterationCount.load() << " | Action: " << actionName 
                  << " | ΔE: " << deltaE << " | ACCEPTED | E: " << nextEnergy 
                  << " | T: " << T);
    } else {
        state.nodes[idxA] = oldNodeA;
        if (action == 0 && idxA != idxB) state.nodes[idxB] = oldNodeB;
        if (useIncRouter) {
            state.incRouter.rollbackPendingMove(state.nodes, *nets);
        }
        invalidatePortCacheForNodeIdx(idxA);
        if (action == 0 && idxA != idxB) invalidatePortCacheForNodeIdx(idxB);
        
        DEBUG_LOG("SA", "Iter " << iterationCount.load() << " | Action: " << actionName 
                  << " | ΔE: " << deltaE << " | REJECTED | T: " << T);
    }
    return accepted;
}

void CompactorSA::syncPull(ThreadState& local, float& outT) {
    std::shared_lock<std::shared_mutex> lock(stateMutex_);
    const bool gridChanged = (local.gridW != currentState.gridW || local.gridH != currentState.gridH);
    // Sync immediately if the active grid changed (e.g., auto-shrink) or global state is better
    if (gridChanged || currentState.energy < local.energy - 1) {
        local.copyFrom(currentState);
        local.portCache.clear();
    }
    // Synchronize temperature
    outT = temperature;
}

void CompactorSA::syncPush(const ThreadState& local, int completedSteps) {
    std::unique_lock<std::shared_mutex> lock(stateMutex_);
    
    // Advance global cooling by the exact number of steps this worker completed since its last push
    if (completedSteps > 0) {
        this->temperature *= std::pow(config.coolingRate, static_cast<float>(completedSteps));
    }

    // Always record valid / better states in bestState and bestValidState (matches ST-SA)
    if (local.isValid() || bestState.nodes.empty() || local.energy < bestState.energy) {
        updateBestStatesUnlocked(local);
    }

    // Only update active currentState if local matches the active grid dimensions
    const bool matchesActiveGrid = (!grid || (local.gridW == grid->width && local.gridH == grid->height));
    if (matchesActiveGrid && (local.energy < currentState.energy || (local.isValid() && !currentState.isValid()))) {
        currentState.copyFrom(local);
    }
}

std::vector<RoutedNet> CompactorSA::evaluateRoutesIncremental(const std::vector<FacilityNode>& nodesToRoute,
                                                              int gridW, int gridH,
                                                              const std::vector<int>& changedNodeIndices,
                                                              RouterWorkspace* workspace) const {
    std::lock_guard<std::mutex> lock(routeCacheMutex_);
    for (int nodeIdx : changedNodeIndices) {
        if (nodeIdx >= 0 && nodeIdx < static_cast<int>(nodeIdxToNets_.size())) {
            for (int netIdx : nodeIdxToNets_[nodeIdx]) {
                routeCache_.invalidateNet(netIdx);
            }
        }
    }

    RouterWorkspace* ws = workspace ? workspace : &sharedRouterWorkspace_;
    return Router::routeAll(nodesToRoute, *nets, gridW, gridH,
                            static_cast<float>(config.zeta),
                            config.enableDynamicPorts,
                            &routeCache_,
                            ws);
}

bool CompactorSA::LayoutState::validateState(const CompactorSA& optimizer) const {
    const int expectedWireLen = optimizer.calcActiveWireLength(nodes, nullptr, /*bypassPortCache=*/true);
    const int expectedOverlap = OptimizerGeometry::calcOverlapArea(nodes);
    const int activeW = (gridW > 0) ? gridW : (optimizer.grid ? optimizer.grid->width : -1);
    const int activeH = (gridH > 0) ? gridH : (optimizer.grid ? optimizer.grid->height : -1);
    const int expectedOOB = (activeW > 0 && activeH > 0)
        ? FixedOutlineGrid(activeW, activeH).calcOutOfBoundsPenalty(nodes, optimizer.ioLineConfig)
        : 0;
    const int expectedPower = optimizer.calcPowerPenalty(nodes);
    const int expectedIO = optimizer.calcIOLinePenalty(nodes, activeW, activeH);

    int expectedUnrouted = optimizer.nets ? static_cast<int>(optimizer.nets->size()) : 0;
    int expectedBends = 0;
    if (optimizer.nets && activeW > 0 && activeH > 0 && optimizer.config.epsilon > 0) {
        const auto ver = Router::verifyRouting(nodes, *optimizer.nets, routing, activeW, activeH,
                                               optimizer.config.enableDynamicPorts);
        if (!ver.valid) {
            return false;
        }
        computeRouteMetrics(routing, static_cast<int>(optimizer.nets->size()),
                            expectedUnrouted, expectedBends);
    }

    const int64_t expectedEnergy =
        static_cast<int64_t>(optimizer.config.alpha) * expectedWireLen +
        static_cast<int64_t>(optimizer.config.beta) * expectedOverlap +
        static_cast<int64_t>(optimizer.config.gamma) * expectedOOB +
        static_cast<int64_t>(optimizer.config.epsilon) * expectedUnrouted +
        static_cast<int64_t>(optimizer.config.zeta) * expectedBends +
        static_cast<int64_t>(optimizer.config.theta) * expectedPower +
        static_cast<int64_t>(optimizer.config.iota) * expectedIO;

    return curWireLen == expectedWireLen &&
           curOverlap == expectedOverlap &&
           curOOB == expectedOOB &&
           curPowerPenalty == expectedPower &&
           curIOLinePenalty == expectedIO &&
           curUnrouted == expectedUnrouted &&
           curBends == expectedBends &&
           energy == expectedEnergy;
}
