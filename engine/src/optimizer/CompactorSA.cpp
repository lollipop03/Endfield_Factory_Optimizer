/**
 * @file CompactorSA.cpp - Simulated Annealing lifecycle, state synchronization, auto-shrink, and LP bridge.
 * MT-SA strategy adapted from:
 * Vales et al. (2003), "A parallel optimization approach for controlling
 * allele diversity in conservation schemes," Mathematical Biosciences.
 */
#include "optimizer/CompactorSA.h"
#include "optimizer/CompactorSAInternal.h"
#include "core/Debug.h"
#include "optimizer/CompactorLP.h"
#include "optimizer/ConstraintGeometry.h"
#include "optimizer/Router.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

using CompactorSADetail::computeRouteMetrics;

const std::vector<LogicNet>& CompactorSA::activeNetsFor(const LayoutState& state) const noexcept {
    if (!state.nets.empty()) return state.nets;
    if (!currentState.nets.empty()) return currentState.nets;
    return nets ? *nets : emptyNets_;
}

void CompactorSA::rebuildNetIndicesUnlocked() {
    mappedNetIndices_.clear();
    mappedNetTransports_.clear();
    nodeIdxToNets_.assign(currentState.nodes.size(), {});
    const auto& activeNets = activeNetsFor(currentState);
    if (!activeNets.empty()) {
        for (size_t netIdx = 0; netIdx < activeNets.size(); ++netIdx) {
            const auto& net = activeNets[netIdx];
            int s = -1, d = -1;
            for (size_t i = 0; i < currentState.nodes.size(); ++i) {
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
    }
    portCache_.clear();
    {
        std::lock_guard<std::mutex> lock(routeCacheMutex_);
        routeCache_.clear();
    }
    rebuildStaticNodeMetaUnlocked();
    stWorkerSynced_ = false;
}

void CompactorSA::rebuildStaticNodeMetaUnlocked() {
    const size_t nCount = currentState.nodes.size();
    movableIndices_.clear();
    movableIndices_.reserve(nCount);
    pylonIndices_.clear();
    nodePowerReach_.assign(nCount, 0);
    nodeConsumesPower_.assign(nCount, 0);
    nodeIsLoaderOrUnloader_.assign(nCount, 0);
    nodeIsWolongIOMember_.assign(nCount, 0);
    depotOutputProviderIndices_.clear();
    depotInputSinkIndices_.clear();
    nodeDepotOutCap_.assign(nCount, 0);
    nodeDepotInCap_.assign(nCount, 0);
    depotBusPortIndices_.clear();

    const auto& gd = GameData::instance();
    const bool isWolong = (ioLineConfig != nullptr && ioLineConfig->isWolong());

    for (size_t i = 0; i < nCount; ++i) {
        const auto& n = currentState.nodes[i];
        if (!n.pinned) {
            movableIndices_.push_back(static_cast<int>(i));
        }

        const int reach = OptimizerGeometry::getNodePowerSupplyReach(n);
        nodePowerReach_[i] = reach;
        if (reach > 0) {
            pylonIndices_.push_back(static_cast<int>(i));
        } else if (!OptimizerGeometry::isExteriorWaterExtractor(n, ioLineConfig)) {
            const auto* ft = gd.getFacilityType(n.typeId);
            if (ft && ft->powerConsumption > 0) {
                nodeConsumesPower_[i] = 1;
            }
        }

        const bool isLoader = isLoaderOrUnloaderType(n.typeId);
        nodeIsLoaderOrUnloader_[i] = isLoader ? 1 : 0;
        if (isWolong &&
            (isDepotBusType(n.typeId) || isLoader || isExternalFluidExtractorType(n.typeId))) {
            nodeIsWolongIOMember_[i] = 1;
        }
        if (isWolong && !n.pinned && isDepotBusPortType(n.typeId)) {
            depotBusPortIndices_.push_back(static_cast<int>(i));
        }

        int convOutCap = 0;
        int convInCap = 0;
        if (const auto* ft = gd.getFacilityType(n.typeId)) {
            convOutCap = static_cast<int>(ft->conveyorOutputPorts.size());
            convInCap = static_cast<int>(ft->conveyorInputPorts.size());
        } else {
            for (const auto& p : n.getLocalOutputs()) {
                if (p.kind == TransportKind::Conveyor) ++convOutCap;
            }
            for (const auto& p : n.getLocalInputs()) {
                if (p.kind == TransportKind::Conveyor) ++convInCap;
            }
        }
        if (isDepotOutputProviderType(n.typeId) && convOutCap > 0) {
            nodeDepotOutCap_[i] = convOutCap;
            depotOutputProviderIndices_.push_back(static_cast<int>(i));
        }
        if (isDepotInputSinkType(n.typeId) && convInCap > 0) {
            nodeDepotInCap_[i] = convInCap;
            depotInputSinkIndices_.push_back(static_cast<int>(i));
        }
    }

    hasConduitNets_ = false;
    for (size_t netIdx = 0; netIdx < mappedNetTransports_.size(); ++netIdx) {
        if (mappedNetTransports_[netIdx] != TransportKind::UndergroundConduit) continue;
        hasConduitNets_ = true;
        if (netIdx < mappedNetIndices_.size()) {
            const int sIdx = mappedNetIndices_[netIdx].first;
            const int dIdx = mappedNetIndices_[netIdx].second;
            if (sIdx >= 0 && sIdx < static_cast<int>(nCount)) nodeIsWolongIOMember_[sIdx] = 1;
            if (dIdx >= 0 && dIdx < static_cast<int>(nCount)) nodeIsWolongIOMember_[dIdx] = 1;
        }
    }

    staticRegionPenalty_ = OptimizerGeometry::calcRegionFacilityPenalty(currentState.nodes, ioLineConfig);
}

void CompactorSA::rebuildNetIndices() {
    std::unique_lock<std::shared_mutex> lock(stateMutex_);
    rebuildNetIndicesUnlocked();
}

void CompactorSA::setPendingSnapshot(const std::vector<FacilityNode>& snap,
                                     const std::vector<LogicNet>* snapNets) {
    std::unique_lock<std::shared_mutex> lock(stateMutex_);
    pendingSnapshot_ = snap;
    pendingSnapshotNets_ = snapNets ? *snapNets : currentState.nets;
}

void CompactorSA::init(const std::vector<FacilityNode>& nodes,
                       const std::vector<LogicNet>& nets,
                       FixedOutlineGrid& grid,
                       const IOLineConfig* ioCfg) {
    DEBUG_LOG("SA", "Initializing optimizer with " << nodes.size() << " nodes, " << nets.size() << " nets");
    DEBUG_LOG("SA", "Grid dimensions: " << grid.width << "x" << grid.height);

    currentState.nodes = nodes;
    currentState.nets = nets;
    this->nets = &nets;
    this->grid = &grid;
    ioLineConfig = ioCfg;

    rebuildNetIndicesUnlocked();

    initialState_ = currentState.nodes;
    initialNets_ = currentState.nets;
    snapshotNets_.clear();
    pendingSnapshot_.clear();
    pendingSnapshotNets_.clear();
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
    lastShrinkFailIter_ = -1000000;
    lastShrinkFailSig_ = 0;
    paretoFrontier_.clear();
}

void CompactorSA::getLatestNodes(std::vector<FacilityNode>& outNodes) const {
    std::shared_lock<std::shared_mutex> lock(stateMutex_);
    outNodes = currentState.nodes;
}

void CompactorSA::getLatestState(std::vector<FacilityNode>& outNodes,
                                 std::vector<RoutedNet>& outRouting,
                                 std::vector<LogicNet>* outNets) const {
    std::shared_lock<std::shared_mutex> lock(stateMutex_);
    outNodes = currentState.nodes;
    outRouting = currentState.routing;
    if (outNets) {
        *outNets = currentState.nets;
    }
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
    lastShrinkFailIter_ = -1000000;
    lastShrinkFailSig_ = 0;
    paretoFrontier_.clear();
    refreshStateUnlocked();
    if (!pendingSnapshot_.empty()) {
        snapshotState = std::move(pendingSnapshot_);
        snapshotNets_ = std::move(pendingSnapshotNets_);
        pendingSnapshot_.clear();
        pendingSnapshotNets_.clear();
    } else {
        snapshotState = currentState.nodes;
        snapshotNets_ = currentState.nets;
    }
    updateBestStatesUnlocked(currentState);
}

void CompactorSA::start() {
    DEBUG_LOG("SA", "Starting optimization");
    DEBUG_LOG("SA", "Temperature: " << config.initialTemp << " | Cooling: " << config.coolingRate);
    
    isRunning = true;
    iterationCount = 0;
    lastLPAttemptIter_ = -1000000;
    lastLPAttemptSignature_ = 0;
    lastShrinkFailIter_ = -1000000;
    lastShrinkFailSig_ = 0;
    {
        std::unique_lock<std::shared_mutex> lock(stateMutex_);
        paretoFrontier_.clear();
    }
    
    // Don't clear if loaded from a saved layout (preserve user's work)
    if (bestState.nodes.empty()) bestState.clear();
    if (bestValidState.nodes.empty()) bestValidState.clear();

    // If no best state exists, save current
    refreshState();
    if (bestState.nodes.empty() || currentState.energy < bestState.energy) {
        bestState = currentState;
    }
    
    if (currentState.isValid()) {
        recordCurrentValidParetoPoint();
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

    if (!pendingSnapshot_.empty()) {
        snapshotState = std::move(pendingSnapshot_);
        snapshotNets_ = std::move(pendingSnapshotNets_);
        pendingSnapshot_.clear();
        pendingSnapshotNets_.clear();
    } else {
        snapshotState = currentState.nodes;
        snapshotNets_ = currentState.nets;
    }
}

void CompactorSA::stop() {
    isRunning = false;
}

void CompactorSA::reset() {
    std::unique_lock<std::shared_mutex> lock(stateMutex_);
    isRunning = false;
    currentState.nodes = initialState_;
    currentState.nets = initialNets_;
    pendingSnapshot_.clear();
    pendingSnapshotNets_.clear();
    temperature = config.initialTemp;
    iterationCount = 0;
    lastLPAttemptIter_ = -1000000;
    lastLPAttemptSignature_ = 0;
    lastShrinkFailIter_ = -1000000;
    lastShrinkFailSig_ = 0;
    paretoFrontier_.clear();
    
    rebuildNetIndicesUnlocked();
    refreshStateUnlocked();
    bestState.clear();
    bestValidState.clear();
    snapshotState.clear();
    snapshotNets_.clear();
}

void CompactorSA::restoreSnapshot() {
    std::unique_lock<std::shared_mutex> lock(stateMutex_);
    isRunning = false;
    if (!snapshotState.empty()) {
        currentState.nodes = snapshotState;
        if (!snapshotNets_.empty() || initialNets_.empty()) {
            currentState.nets = snapshotNets_;
        }
        rebuildNetIndicesUnlocked();
        
        refreshStateUnlocked();
        iterationCount = 0;
    }
}

bool CompactorSA::hasBestValidState() const {
    std::shared_lock<std::shared_mutex> lock(stateMutex_);
    return !bestValidState.nodes.empty() && bestValidState.isValid();
}

std::vector<CompactorSA::ParetoPoint> CompactorSA::getParetoFrontier() const {
    std::shared_lock<std::shared_mutex> lock(stateMutex_);
    return paretoFrontier_;
}

void CompactorSA::recordCurrentValidParetoPoint() {
    std::unique_lock<std::shared_mutex> lock(stateMutex_);
    recordParetoPointUnlocked(currentState);
}

void CompactorSA::recordParetoPointUnlocked(const LayoutState& candidate,
                                            const std::vector<RoutedNet>* routesOverride) {
    if (!candidate.isValid() || candidate.gridW <= 0 || candidate.gridH <= 0 || config.epsilon <= 0) {
        return;
    }
    const auto& activeRoutes = routesOverride ? *routesOverride : candidate.routing;
    if (!activeNetsFor(candidate).empty() && activeRoutes.empty()) {
        return;
    }
    constexpr size_t kMaxParetoPoints = 16;

    ParetoPoint pt;
    pt.gridW = candidate.gridW;
    pt.gridH = candidate.gridH;
    pt.area = candidate.gridW * candidate.gridH;
    pt.bends = candidate.curBends;
    pt.energy = candidate.energy;
    for (const auto& r : activeRoutes) {
        if (r.success) pt.routedLength += r.length;
    }

    for (const auto& e : paretoFrontier_) {
        if (e.area <= pt.area && e.routedLength <= pt.routedLength &&
            (e.area < pt.area || e.routedLength < pt.routedLength ||
             e.bends < pt.bends || (e.bends == pt.bends && e.energy <= pt.energy))) {
            return;
        }
    }

    paretoFrontier_.erase(
        std::remove_if(paretoFrontier_.begin(), paretoFrontier_.end(),
                       [&](const ParetoPoint& e) {
                           return pt.area <= e.area && pt.routedLength <= e.routedLength &&
                                  (pt.area < e.area || pt.routedLength < e.routedLength ||
                                   pt.bends < e.bends || (pt.bends == e.bends && pt.energy < e.energy));
                       }),
        paretoFrontier_.end());
    paretoFrontier_.push_back(pt);
    std::sort(paretoFrontier_.begin(), paretoFrontier_.end(),
              [](const ParetoPoint& a, const ParetoPoint& b) {
                  if (a.area != b.area) return a.area < b.area;
                  return a.routedLength < b.routedLength;
              });

    while (paretoFrontier_.size() > kMaxParetoPoints) {
        size_t dropIdx = 1;
        int minGap = std::numeric_limits<int>::max();
        for (size_t i = 1; i + 1 < paretoFrontier_.size(); ++i) {
            const int gap = paretoFrontier_[i + 1].area - paretoFrontier_[i - 1].area;
            if (gap < minGap) {
                minGap = gap;
                dropIdx = i;
            }
        }
        paretoFrontier_.erase(paretoFrontier_.begin() + static_cast<ptrdiff_t>(dropIdx));
    }
}

void CompactorSA::syncState(const std::vector<FacilityNode>& externalNodes,
                            const std::vector<RoutedNet>& routedNets,
                            const std::vector<LogicNet>* externalNets) {
    std::unique_lock<std::shared_mutex> lock(stateMutex_);
    bool topologyChanged = (externalNodes.size() != currentState.nodes.size());
    bool pinnedChanged = false;
    if (!topologyChanged) {
        for (size_t i = 0; i < externalNodes.size(); ++i) {
            if (externalNodes[i].id != currentState.nodes[i].id ||
                externalNodes[i].typeId != currentState.nodes[i].typeId) {
                topologyChanged = true;
                break;
            }
            if (externalNodes[i].pinned != currentState.nodes[i].pinned) {
                pinnedChanged = true;
            }
        }
    }
    if (externalNets != nullptr) {
        if (!topologyChanged) {
            if (externalNets->size() != currentState.nets.size()) {
                topologyChanged = true;
            } else {
                for (size_t i = 0; i < externalNets->size(); ++i) {
                    if ((*externalNets)[i].srcId != currentState.nets[i].srcId ||
                        (*externalNets)[i].dstId != currentState.nets[i].dstId ||
                        (*externalNets)[i].transport != currentState.nets[i].transport) {
                        topologyChanged = true;
                        break;
                    }
                }
            }
        }
        currentState.nets = *externalNets;
    }
    currentState.nodes = externalNodes;
    currentState.routing = routedNets;
    if (topologyChanged) {
        rebuildNetIndicesUnlocked();
    } else if (pinnedChanged) {
        rebuildStaticNodeMetaUnlocked();
    }
    
    const auto& activeNets = activeNetsFor(currentState);
    // Basic stats from nodes - all return int now
    portCache_.clear();
    currentState.curWireLen = calcActiveWireLength(currentState.nodes, activeNets);
    currentState.curOverlap = calcOverlapArea();
    currentState.curOOB = grid ? grid->calcOutOfBoundsPenalty(currentState.nodes, ioLineConfig) : 0;
    currentState.curPowerPenalty = calcPowerPenalty();
    currentState.curIOLinePenalty = calcIOLinePenalty(currentState.nodes, activeNets,
                                                      grid ? grid->width : -1,
                                                      grid ? grid->height : -1);
    currentState.gridW = grid ? grid->width : -1;
    currentState.gridH = grid ? grid->height : -1;

    // Routing stats
    if (config.epsilon <= 0) {
        currentState.curUnrouted = 0;
        currentState.curBends = 0;
    } else if (!routedNets.empty()) {
        computeRouteMetrics(routedNets,
                            static_cast<int>(activeNets.size()),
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
        recordParetoPointUnlocked(candidate);
    }
}

bool CompactorSA::tryAutoShrinkStepLocked(int minGridSize, int alternationPeriod) {
    constexpr int kShrinkFailCooldownIters = 64;
    std::vector<FacilityNode> snapNodes;
    std::vector<LogicNet> snapNets;
    int originalW = -1;
    int originalH = -1;
    int curIter = 0;
    uint64_t sig = 0;
    bool canShrinkW = false;
    bool canShrinkH = false;
    const IOLineConfig* snapIO = nullptr;
    IOLineConfig snapIOVal;
    SAConfig snapCfg;

    {
        std::shared_lock<std::shared_mutex> lock(stateMutex_);
        if (!grid || !currentState.isValid()) return false;

        minGridSize = std::max(minGridSize, 1);
        alternationPeriod = std::max(alternationPeriod, 1);
        canShrinkW = grid->width > minGridSize;
        canShrinkH = grid->height > minGridSize;
        if (!canShrinkW && !canShrinkH) return false;

        curIter = std::max(0, iterationCount.load(std::memory_order_relaxed));
        const auto& activeNets = activeNetsFor(currentState);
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
            mix(static_cast<uint64_t>(n.pinned ? 1u : 0u));
        }
        for (const auto& net : activeNets) {
            mix(static_cast<uint64_t>(static_cast<uint32_t>(net.srcId)));
            mix(static_cast<uint64_t>(static_cast<uint32_t>(net.dstId)));
        }
        if (sig == lastShrinkFailSig_ && curIter - lastShrinkFailIter_ < kShrinkFailCooldownIters) {
            return false;
        }

        snapNodes = currentState.nodes;
        snapNets = activeNets;
        originalW = grid->width;
        originalH = grid->height;
        snapIO = ioLineConfig;
        if (ioLineConfig) snapIOVal = *ioLineConfig;
        snapCfg = config;
    }

    autoShrinkProbes_.fetch_add(1, std::memory_order_relaxed);
    const IOLineConfig* activeIO = snapIO ? &snapIOVal : nullptr;
    const bool preferWidth = ((curIter / alternationPeriod) % 2) == 0;
    RouterWorkspace localWs;

    int chosenW = originalW;
    int chosenH = originalH;
    std::vector<FacilityNode> chosenNodes;
    std::vector<RoutedNet> chosenRoutes;
    int chosenBends = 0;

    auto tryAxis = [&](bool shrinkWidth) -> bool {
        if ((shrinkWidth && !canShrinkW) || (!shrinkWidth && !canShrinkH)) return false;
        const int candW = shrinkWidth ? (originalW - 1) : originalW;
        const int candH = shrinkWidth ? originalH : (originalH - 1);
        std::vector<FacilityNode> candNodes = snapNodes;

        // Keep East/South exterior Wolong fluid extractors flush against the shrinking grid edge.
        if (activeIO && activeIO->isWolong()) {
            for (auto& n : candNodes) {
                if (n.pinned || !isExternalFluidExtractorType(n.typeId)) continue;
                if (shrinkWidth && n.x == originalW) {
                    n.x = candW;
                    n.invalidatePortCache();
                } else if (!shrinkWidth && n.y == originalH) {
                    n.y = candH;
                    n.invalidatePortCache();
                }
            }
        }

        if (FixedOutlineGrid(candW, candH).calcOutOfBoundsPenalty(candNodes, activeIO) != 0) return false;
        if (OptimizerGeometry::calcOverlapArea(candNodes) != 0) return false;
        if (OptimizerGeometry::calcPowerPenalty(candNodes, activeIO) != 0) return false;
        if (OptimizerGeometry::calcIOLinePenalty(candNodes, activeIO, &snapNets, candW, candH) != 0) return false;

        std::vector<RoutedNet> candRoutes;
        int candUnrouted = 0;
        int candBends = 0;
        if (!snapNets.empty() && snapCfg.epsilon > 0) {
            candRoutes = Router::routeAll(candNodes, snapNets, candW, candH,
                                          static_cast<float>(snapCfg.zeta),
                                          snapCfg.enableDynamicPorts, nullptr, &localWs);
            computeRouteMetrics(candRoutes, static_cast<int>(snapNets.size()), candUnrouted, candBends);
            if (candUnrouted != 0) return false;
        }

        chosenW = candW;
        chosenH = candH;
        chosenNodes = std::move(candNodes);
        chosenRoutes = std::move(candRoutes);
        chosenBends = candBends;
        return true;
    };

    const bool shrunk = tryAxis(preferWidth) || tryAxis(!preferWidth);

    std::unique_lock<std::shared_mutex> lock(stateMutex_);
    if (!grid || grid->width != originalW || grid->height != originalH) {
        return false;
    }
    if (!shrunk) {
        lastShrinkFailIter_ = curIter;
        lastShrinkFailSig_ = sig;
        return false;
    }
    if (currentState.nodes.size() != snapNodes.size() ||
        currentState.nets.size() != snapNets.size()) {
        return false;
    }
    for (size_t i = 0; i < snapNets.size(); ++i) {
        if (currentState.nets[i].srcId != snapNets[i].srcId ||
            currentState.nets[i].dstId != snapNets[i].dstId) {
            return false;
        }
    }
    if (ioLineConfig != snapIO ||
        (ioLineConfig &&
         (ioLineConfig->region != snapIOVal.region ||
          ioLineConfig->lengths != snapIOVal.lengths ||
          ioLineConfig->waterSides != snapIOVal.waterSides ||
          ioLineConfig->maxBusPorts != snapIOVal.maxBusPorts ||
          ioLineConfig->maxBusSections != snapIOVal.maxBusSections))) {
        return false;
    }

    portCache_.clear();
    const int newWireLen = calcActiveWireLength(chosenNodes, snapNets);
    const int64_t newEnergy = static_cast<int64_t>(snapCfg.alpha) * newWireLen +
                              static_cast<int64_t>(snapCfg.zeta) * chosenBends;

    grid->width = chosenW;
    grid->height = chosenH;
    currentState.nodes = std::move(chosenNodes);
    currentState.routing = std::move(chosenRoutes);
    currentState.gridW = chosenW;
    currentState.gridH = chosenH;
    currentState.curWireLen = newWireLen;
    currentState.curOverlap = 0;
    currentState.curOOB = 0;
    currentState.curPowerPenalty = 0;
    currentState.curIOLinePenalty = 0;
    currentState.curUnrouted = 0;
    currentState.curBends = chosenBends;
    currentState.energy = newEnergy;

    {
        std::lock_guard<std::mutex> cacheLock(routeCacheMutex_);
        routeCache_.clear();
    }
    lastShrinkFailSig_ = 0;
    updateBestStatesUnlocked(currentState);
    stWorkerSynced_ = false;
    return true;
}

bool CompactorSA::tryLPCompactionStep(bool allowShrinkGrid, int minGridSize, int cooldownIterations) {
    std::vector<FacilityNode> snapNodes;
    std::vector<LogicNet> snapNets;
    std::vector<RoutedNet> snapRoutes;
    int snapGridW = -1;
    int snapGridH = -1;
    int curIter = 0;
    uint64_t sig = 0;
    const IOLineConfig* snapIO = nullptr;
    IOLineConfig snapIOVal;
    SAConfig snapCfg;

    {
        std::shared_lock<std::shared_mutex> lock(stateMutex_);
        if (!grid || currentState.nodes.empty() || !currentState.isValid()) {
            return false;
        }
        curIter = std::max(0, iterationCount.load(std::memory_order_relaxed));
        cooldownIterations = std::max(1, cooldownIterations);
        if (curIter - lastLPAttemptIter_ < cooldownIterations) {
            return false;
        }

        const auto& activeNets = activeNetsFor(currentState);
        // FNV-1a signature over grid + poses + net endpoints skips identical stalled layouts with zero LP work.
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
            mix(static_cast<uint64_t>(n.pinned ? 1u : 0u));
        }
        for (const auto& net : activeNets) {
            mix(static_cast<uint64_t>(static_cast<uint32_t>(net.srcId)));
            mix(static_cast<uint64_t>(static_cast<uint32_t>(net.dstId)));
        }
        if (sig == lastLPAttemptSignature_) {
            return false;
        }

        snapNodes = currentState.nodes;
        snapNets = activeNets;
        snapRoutes = currentState.routing;
        snapGridW = grid->width;
        snapGridH = grid->height;
        snapIO = ioLineConfig;
        if (ioLineConfig) snapIOVal = *ioLineConfig;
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

    const auto lpRes = CompactorLP::compact(snapNodes, snapNets, opts);
    if (!lpRes.improved || !lpRes.valid) {
        return false;
    }

    std::unique_lock<std::shared_mutex> lock(stateMutex_);
    if (!grid || currentState.nodes.size() != snapNodes.size() ||
        currentState.nets.size() != snapNets.size()) {
        return false;
    }
    for (size_t i = 0; i < snapNets.size(); ++i) {
        if (currentState.nets[i].srcId != snapNets[i].srcId ||
            currentState.nets[i].dstId != snapNets[i].dstId) {
            return false; // Depot IO endpoints changed while LP ran; discard stale result.
        }
    }

    if (ioLineConfig != snapIO ||
        (ioLineConfig &&
         (ioLineConfig->region != snapIOVal.region ||
          ioLineConfig->lengths != snapIOVal.lengths ||
          ioLineConfig->waterSides != snapIOVal.waterSides ||
          ioLineConfig->maxBusPorts != snapIOVal.maxBusPorts ||
          ioLineConfig->maxBusSections != snapIOVal.maxBusSections))) {
        return false; // IO/region configuration changed while LP ran; discard stale result.
    }

    int newUnrouted = 0;
    int newBends = 0;
    computeRouteMetrics(lpRes.routes, static_cast<int>(snapNets.size()), newUnrouted, newBends);
    if (newUnrouted != 0) {
        return false;
    }

    portCache_.clear();
    const int newWireLen = calcActiveWireLength(snapNodes, snapNets);
    const int newOverlap = OptimizerGeometry::calcOverlapArea(snapNodes);
    const int newOOB = FixedOutlineGrid(lpRes.gridW, lpRes.gridH).calcOutOfBoundsPenalty(snapNodes, snapIO);
    const int newPowerPenalty = calcPowerPenalty(snapNodes);
    const int newIOLinePenalty = calcIOLinePenalty(snapNodes, snapNets, lpRes.gridW, lpRes.gridH);
    if (newOverlap != 0 || newOOB != 0 ||
        (currentState.isValid() && (newPowerPenalty != 0 || newIOLinePenalty != 0))) {
        return false;
    }
    const int64_t newEnergy = static_cast<int64_t>(snapCfg.alpha) * newWireLen +
                              static_cast<int64_t>(snapCfg.beta) * newOverlap +
                              static_cast<int64_t>(snapCfg.gamma) * newOOB +
                              static_cast<int64_t>(snapCfg.epsilon) * newUnrouted +
                              static_cast<int64_t>(snapCfg.zeta) * newBends +
                              static_cast<int64_t>(snapCfg.theta) * newPowerPenalty +
                              static_cast<int64_t>(snapCfg.iota) * newIOLinePenalty;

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
    currentState.curOverlap = newOverlap;
    currentState.curOOB = newOOB;
    currentState.curPowerPenalty = newPowerPenalty;
    currentState.curIOLinePenalty = newIOLinePenalty;
    currentState.curUnrouted = newUnrouted;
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
    const auto& activeNets = activeNetsFor(currentState);
    currentState.curWireLen = calcActiveWireLength(currentState.nodes, activeNets);
    currentState.curOverlap = calcOverlapArea();
    currentState.curOOB = grid ? grid->calcOutOfBoundsPenalty(currentState.nodes, ioLineConfig) : 0;
    currentState.curPowerPenalty = calcPowerPenalty();
    currentState.curIOLinePenalty = calcIOLinePenalty(currentState.nodes, activeNets,
                                                      grid ? grid->width : -1,
                                                      grid ? grid->height : -1);
    currentState.gridW = grid ? grid->width : -1;
    currentState.gridH = grid ? grid->height : -1;
    
    if (grid && !activeNets.empty() && config.epsilon > 0) {
        currentState.routing = evaluateRoutes(currentState.nodes, activeNets);
        computeRouteMetrics(currentState.routing,
                            static_cast<int>(activeNets.size()),
                            currentState.curUnrouted,
                            currentState.curBends);
    } else {
        currentState.routing.clear();
        // Routing is unscored when epsilon <= 0, so an empty route set is not a violation.
        currentState.curUnrouted = 0;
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

void CompactorSA::stopAndRestoreBest() {
    std::unique_lock<std::shared_mutex> lock(stateMutex_);
    if (!bestValidState.nodes.empty() && bestValidState.isValid()) {
        DEBUG_LOG("SA", "RESTORING BEST VALID STATE | Energy: " << bestValidState.energy 
                  << " | Nodes: " << bestValidState.nodes.size()
                  << " | Routing: " << bestValidState.routing.size()
                  << " | Grid: " << bestValidState.gridW << "x" << bestValidState.gridH);
        currentState = bestValidState;
        rebuildNetIndicesUnlocked();
        if (grid && bestValidState.gridW > 0 && bestValidState.gridH > 0) {
            grid->width = bestValidState.gridW;
            grid->height = bestValidState.gridH;
        }
    } else if (!bestState.nodes.empty()) {
        DEBUG_LOG("SA", "No valid state found. Restoring BEST STATE | Energy: " << bestState.energy);
        currentState = bestState;
        rebuildNetIndicesUnlocked();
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

bool CompactorSA::LayoutState::validateState(const CompactorSA& optimizer) const {
    const auto& activeNets = optimizer.activeNetsFor(*this);
    const int expectedWireLen = optimizer.calcActiveWireLength(nodes, activeNets, nullptr, /*bypassPortCache=*/true);
    const int expectedOverlap = OptimizerGeometry::calcOverlapArea(nodes);
    const int activeW = (gridW > 0) ? gridW : (optimizer.grid ? optimizer.grid->width : -1);
    const int activeH = (gridH > 0) ? gridH : (optimizer.grid ? optimizer.grid->height : -1);
    const int expectedOOB = (activeW > 0 && activeH > 0)
        ? FixedOutlineGrid(activeW, activeH).calcOutOfBoundsPenalty(nodes, optimizer.ioLineConfig)
        : 0;
    const int expectedPower = optimizer.calcPowerPenalty(nodes);
    const int expectedIO = optimizer.calcIOLinePenalty(nodes, activeNets, activeW, activeH);

    int expectedUnrouted = (optimizer.config.epsilon > 0)
        ? static_cast<int>(activeNets.size())
        : 0;
    int expectedBends = 0;
    if (!activeNets.empty() && activeW > 0 && activeH > 0 && optimizer.config.epsilon > 0) {
        const auto ver = Router::verifyRouting(nodes, activeNets, routing, activeW, activeH,
                                               optimizer.config.enableDynamicPorts);
        if (!ver.valid) {
            return false;
        }
        computeRouteMetrics(routing, static_cast<int>(activeNets.size()),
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
