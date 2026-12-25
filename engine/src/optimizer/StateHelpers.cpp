/**
 * @file StateHelpers.cpp
 * @brief Shared optimizer session, state management, and validation utilities for CLI and GUI.
 */

#include "optimizer/StateHelpers.h"
#include "optimizer/CompactorLP.h"
#include "optimizer/PylonManager.h"
#include "optimizer/Router.h"
#include "core/Debug.h"
#include "core/GameData.h"
#include <algorithm>
#include <unordered_map>

namespace {

int sumRouteIntersections(const std::vector<RoutedNet>& routes) {
    int total = 0;
    for (const auto& r : routes) {
        if (!r.success) continue;
        total += r.intersections;
    }
    return total;
}

bool samePlacementAndGrid(const CompactorSA::LayoutState& a, const CompactorSA::LayoutState& b) {
    if (a.gridW != b.gridW || a.gridH != b.gridH ||
        a.nodes.size() != b.nodes.size() || a.nets.size() != b.nets.size()) {
        return false;
    }
    for (size_t i = 0; i < a.nodes.size(); ++i) {
        if (a.nodes[i].id != b.nodes[i].id ||
            a.nodes[i].x != b.nodes[i].x ||
            a.nodes[i].y != b.nodes[i].y ||
            a.nodes[i].rotation != b.nodes[i].rotation) {
            return false;
        }
    }
    for (size_t i = 0; i < a.nets.size(); ++i) {
        if (a.nets[i].srcId != b.nets[i].srcId ||
            a.nets[i].dstId != b.nets[i].dstId ||
            a.nets[i].srcPortIdx != b.nets[i].srcPortIdx ||
            a.nets[i].dstPortIdx != b.nets[i].dstPortIdx ||
            a.nets[i].transport != b.nets[i].transport) {
            return false;
        }
    }
    return true;
}

void rebuildConnectedNodeIdsFromNets(std::vector<FacilityNode>& nodes,
                                     const std::vector<LogicNet>& nets) {
    std::unordered_map<int, size_t> idToIdx;
    idToIdx.reserve(nodes.size() * 2 + 1);
    for (size_t i = 0; i < nodes.size(); ++i) {
        nodes[i].connectedNodeIds.clear();
        idToIdx[nodes[i].id] = i;
    }
    for (const auto& net : nets) {
        auto itS = idToIdx.find(net.srcId);
        auto itD = idToIdx.find(net.dstId);
        if (itS == idToIdx.end() || itD == idToIdx.end()) continue;
        auto& sConn = nodes[itS->second].connectedNodeIds;
        if (std::find(sConn.begin(), sConn.end(), net.dstId) == sConn.end()) {
            sConn.push_back(net.dstId);
        }
        auto& dConn = nodes[itD->second].connectedNodeIds;
        if (std::find(dConn.begin(), dConn.end(), net.srcId) == dConn.end()) {
            dConn.push_back(net.srcId);
        }
    }
}

void refreshRoutesPreservingValid(OptimizerHelpers::OptimizerSession& session,
                                  std::vector<RoutedNet> fallbackRoutes = {}) {
    const auto savedNets = session.nets;
    if (fallbackRoutes.empty() &&
        session.sa.currentState.isValid() &&
        session.sa.currentState.routing.size() == session.nets.size()) {
        fallbackRoutes = session.sa.currentState.routing;
    }

    auto restoreVerifiedFallback = [&](std::vector<RoutedNet>& candidateRoutes) -> bool {
        if (candidateRoutes.size() != savedNets.size()) {
            return false;
        }
        session.nets = savedNets;
        const auto check = Router::verifyRouting(session.nodes,
                                                 session.nets,
                                                 candidateRoutes,
                                                 session.grid.width,
                                                 session.grid.height,
                                                 session.sa.config.enableDynamicPorts);
        if (!check.valid || check.verifiedSuccessCount != static_cast<int>(session.nets.size())) {
            return false;
        }
        session.routedNets = std::move(candidateRoutes);
        for (const auto& rNet : session.routedNets) {
            if (rNet.success &&
                rNet.netIdx >= 0 && rNet.netIdx < static_cast<int>(session.nets.size()) &&
                rNet.srcPortIdx >= 0 && rNet.dstPortIdx >= 0) {
                session.nets[rNet.netIdx].srcPortIdx = rNet.srcPortIdx;
                session.nets[rNet.netIdx].dstPortIdx = rNet.dstPortIdx;
            }
        }
        session.sa.syncState(session.nodes, session.routedNets, &session.nets);
        session.routingDirty = false;
        return true;
    };

    session.routingDirty = true;
    session.updateRoutes(true);
    if (session.sa.currentState.isValid()) {
        std::vector<RoutedNet> preCommitRoutes = session.routedNets;
        session.commitRoutedPorts();
        if (!session.sa.currentState.isValid()) {
            if (restoreVerifiedFallback(preCommitRoutes)) {
                return;
            }
        } else {
            return;
        }
    }

    if (!fallbackRoutes.empty()) {
        restoreVerifiedFallback(fallbackRoutes);
    }
}

} // namespace

namespace OptimizerHelpers {

BlueprintParser::LayoutStats makeStatsFromState(const CompactorSA::LayoutState& state) {
    BlueprintParser::LayoutStats stats;
    stats.energy = state.energy;
    stats.wireLength = state.curWireLen;
    stats.overlap = state.curOverlap;
    stats.outOfBounds = state.curOOB;
    stats.unrouted = state.curUnrouted;
    stats.bends = state.curBends;
    stats.intersections = sumRouteIntersections(state.routing);
    stats.powerPenalty = state.curPowerPenalty;
    stats.ioLinePenalty = state.curIOLinePenalty;
    stats.gridWidth = state.gridW;
    stats.gridHeight = state.gridH;
    stats.isValid = state.isValid();
    return stats;
}

bool tryAutoShrinkStep(CompactorSA& sa,
                       FixedOutlineGrid& grid,
                       int minGridSize,
                       int alternationPeriod) {
    if (sa.grid != &grid) {
        sa.grid = &grid;
    }
    return sa.tryAutoShrinkStepLocked(minGridSize, alternationPeriod);
}

BlueprintParser::OptimizerStateMetadata makeOptimizerStateMetadata(const CompactorSA& sa) {
    BlueprintParser::OptimizerStateMetadata meta;
    meta.hasState = true;
    meta.currentState = makeStatsFromState(sa.currentState);
    meta.currentRouting = sa.currentState.routing;
    meta.autoBridgeNodes.clear();
    
    if (sa.hasBestValidState()) {
        meta.hasBestValidState = true;
        meta.bestValidState = makeStatsFromState(sa.bestValidState);
        meta.bestValidNodes = sa.bestValidState.nodes;
        meta.bestValidNets = sa.bestValidState.nets;
        meta.bestValidRouting = sa.bestValidState.routing;
        meta.bestValidGridWidth = sa.bestValidState.gridW;
        meta.bestValidGridHeight = sa.bestValidState.gridH;
        meta.bestValidStateIsStale = false;
    } else {
        meta.hasBestValidState = false;
    }
    
    meta.iteration = sa.iterationCount.load();
    meta.temperature = sa.temperature;
    meta.isRunning = sa.isRunning;
    return meta;
}

bool applyBestValidState(CompactorSA& sa,
                         FixedOutlineGrid& grid,
                         std::vector<FacilityNode>& nodes,
                         std::vector<LogicNet>& nets,
                         bool recalculateRouting,
                         bool enableDynamicPorts) {
    if (!sa.hasBestValidState()) {
        return false;
    }
    
    DEBUG_LOG("ApplyBest", "BEFORE: grid=" << grid.width << "x" << grid.height 
              << " | bestGrid=" << sa.bestValidState.gridW << "x" << sa.bestValidState.gridH
              << " | nodes[0]=(" << (nodes.empty() ? -1 : nodes[0].x) << "," << (nodes.empty() ? -1 : nodes[0].y) << ")"
              << " | bestValidState.nodes[0]=(" << (sa.bestValidState.nodes.empty() ? -1 : sa.bestValidState.nodes[0].x) 
              << "," << (sa.bestValidState.nodes.empty() ? -1 : sa.bestValidState.nodes[0].y) << ")");
    
    nodes = sa.bestValidState.nodes;
    if (!sa.bestValidState.nets.empty()) {
        nets = sa.bestValidState.nets;
    }
    sa.currentState = sa.bestValidState;
    if (sa.currentState.nets.empty()) {
        sa.currentState.nets = nets;
    }
    sa.rebuildNetIndices();
    
    if (sa.bestValidState.gridW > 0 && sa.bestValidState.gridH > 0) {
        grid.width = sa.bestValidState.gridW;
        grid.height = sa.bestValidState.gridH;
    }
    
    if (recalculateRouting) {
        auto routedNets = Router::routeAll(nodes, nets, grid.width, grid.height,
                                           static_cast<float>(sa.config.zeta), enableDynamicPorts);
        sa.syncState(nodes, routedNets, &nets);
    }
    
    DEBUG_LOG("ApplyBest", "AFTER: grid=" << grid.width << "x" << grid.height 
              << " | nodes[0]=(" << (nodes.empty() ? -1 : nodes[0].x) << "," << (nodes.empty() ? -1 : nodes[0].y) << ")"
              << " | currentState.nodes[0]=(" << (sa.currentState.nodes.empty() ? -1 : sa.currentState.nodes[0].x)
              << "," << (sa.currentState.nodes.empty() ? -1 : sa.currentState.nodes[0].y) << ")");
    
    return true;
}

bool restoreBestStateFromMetadata(CompactorSA& sa,
                                  const BlueprintParser::OptimizerStateMetadata& savedState) {
    if (!savedState.hasBestValidState || savedState.bestValidNodes.empty()) {
        return false;
    }
    
    sa.bestValidState.nodes = savedState.bestValidNodes;
    sa.bestValidState.nets = !savedState.bestValidNets.empty()
        ? savedState.bestValidNets
        : sa.activeNetsFor(sa.currentState);
    sa.bestValidState.routing = savedState.bestValidRouting;
    sa.bestValidState.energy = savedState.bestValidState.energy;
    sa.bestValidState.curWireLen = savedState.bestValidState.wireLength;
    sa.bestValidState.curOverlap = savedState.bestValidState.overlap;
    sa.bestValidState.curOOB = savedState.bestValidState.outOfBounds;
    sa.bestValidState.curUnrouted = savedState.bestValidState.unrouted;
    sa.bestValidState.curBends = savedState.bestValidState.bends;
    sa.bestValidState.curPowerPenalty = savedState.bestValidState.powerPenalty;
    sa.bestValidState.curIOLinePenalty = savedState.bestValidState.ioLinePenalty;
    sa.bestValidState.gridW = savedState.bestValidGridWidth;
    sa.bestValidState.gridH = savedState.bestValidGridHeight;
    
    // VALIDATION check when metadata claimed zero unrouted nets without storing routes
    if (sa.bestValidState.curUnrouted == 0 && sa.bestValidState.routing.empty() && 
        sa.grid && !sa.bestValidState.nets.empty() && !sa.bestValidState.nodes.empty()) {
        
        const int gridW = sa.bestValidState.gridW > 0 ? sa.bestValidState.gridW : sa.grid->width;
        const int gridH = sa.bestValidState.gridH > 0 ? sa.bestValidState.gridH : sa.grid->height;
        
        auto routes = Router::routeAll(sa.bestValidState.nodes, sa.bestValidState.nets, gridW, gridH,
                                       static_cast<float>(sa.config.zeta),
                                       sa.config.enableDynamicPorts);
        int actualUnrouted = static_cast<int>(sa.bestValidState.nets.size());
        int actualBends = 0;

        for (const auto& r : routes) {
            if (r.success) {
                actualUnrouted--;
                actualBends += r.bends;
            }
        }
        
        if (actualUnrouted != 0) {
            DEBUG_LOG("Restore", "WARNING: Restored state claimed unrouted=0 but actual routing fails - marking as invalid");
            sa.bestValidState.curUnrouted = actualUnrouted;
            sa.bestValidState.curBends = actualBends;
        } else {
            sa.bestValidState.routing = routes;
            sa.bestValidState.curBends = actualBends;
        }
    }
    
    return sa.hasBestValidState();
}

// --- OptimizerSession ---

OptimizerSession::OptimizerSession() {
    initEmpty(Defaults::GRID_WIDTH, Defaults::GRID_HEIGHT);
}

OptimizerSession::~OptimizerSession() {
    stopAndJoin();
}

void OptimizerSession::initEmpty(int width, int height) {
    stopAndJoin();
    runPylonsAdded_ = 0;
    phase = "idle";
    nodes.clear();
    nets.clear();
    routedNets.clear();
    grid = FixedOutlineGrid(width, height);
    ioLineConfig = IOLineConfig{};
    ioLineConfig.enabled = true;
    sa.init(nodes, nets, grid, &ioLineConfig);
    routingDirty = true;
}

void OptimizerSession::applyLoadedLayout(BlueprintParser::Layout&& layout,
                                         int gridWidthOverride,
                                         int gridHeightOverride,
                                         int northIOOverride,
                                         int westIOOverride,
                                         int regionOverride,
                                         const std::array<bool, 4>* waterSidesOverride) {
    stopAndJoin();
    runPylonsAdded_ = 0;

    nodes = std::move(layout.nodes);
    nets = std::move(layout.nets);
    ioLineConfig = std::move(layout.ioLines);
    ioLineConfig.enabled = true;

    if (regionOverride == static_cast<int>(RegionMode::ValleyIV)) {
        ioLineConfig.region = RegionMode::ValleyIV;
    } else if (regionOverride == static_cast<int>(RegionMode::Wolong)) {
        ioLineConfig.region = RegionMode::Wolong;
    }
    if (waterSidesOverride != nullptr) {
        ioLineConfig.waterSides = *waterSidesOverride;
    }

    if (northIOOverride >= 0) {
        ioLineConfig.lengths[IOLineConfig::DIR_N] = std::clamp(
            northIOOverride, Defaults::MIN_IO_LENGTH, Defaults::MAX_IO_LENGTH);
    }
    if (westIOOverride >= 0) {
        ioLineConfig.lengths[IOLineConfig::DIR_W] = std::clamp(
            westIOOverride, Defaults::MIN_IO_LENGTH, Defaults::MAX_IO_LENGTH);
    }

    int targetW = grid.width;
    int targetH = grid.height;
    if (layout.optimizerState.hasState &&
        layout.optimizerState.currentState.gridWidth > 0 &&
        layout.optimizerState.currentState.gridHeight > 0) {
        targetW = layout.optimizerState.currentState.gridWidth;
        targetH = layout.optimizerState.currentState.gridHeight;
    }
    if (gridWidthOverride > 0) {
        targetW = gridWidthOverride;
    }
    if (gridHeightOverride > 0) {
        targetH = gridHeightOverride;
    }
    grid = FixedOutlineGrid(targetW, targetH);

    sa.init(nodes, nets, grid, &ioLineConfig);

    // Restore bestValidState AFTER sa.init() so init() does not clear it.
    if (restoreBestStateFromMetadata(sa, layout.optimizerState)) {
        if (sa.bestState.nodes.empty() || sa.bestValidState.energy < sa.bestState.energy) {
            sa.bestState = sa.bestValidState;
        }
    }

    const bool savedGridMatches =
        layout.optimizerState.hasState &&
        layout.optimizerState.currentState.gridWidth == grid.width &&
        layout.optimizerState.currentState.gridHeight == grid.height;

    if (savedGridMatches && !layout.optimizerState.currentRouting.empty()) {
        routedNets = layout.optimizerState.currentRouting;
        sa.syncState(nodes, routedNets, &nets);
        routingDirty = false;
    } else {
        routingDirty = true;
        updateRoutes(true);
    }
}

bool OptimizerSession::loadLayout(const std::string& path,
                                  int gridWidthOverride,
                                  int gridHeightOverride,
                                  int northIOOverride,
                                  int westIOOverride,
                                  int regionOverride,
                                  const std::array<bool, 4>* waterSidesOverride) {
    BlueprintParser::Layout layout;
    if (!BlueprintParser::loadLayout(layout, path)) {
        return false;
    }

    applyLoadedLayout(std::move(layout), gridWidthOverride, gridHeightOverride,
                      northIOOverride, westIOOverride, regionOverride, waterSidesOverride);
    return true;
}

bool OptimizerSession::loadLayoutFromJson(const std::string& jsonText,
                                          int gridWidthOverride,
                                          int gridHeightOverride,
                                          int northIOOverride,
                                          int westIOOverride,
                                          int regionOverride,
                                          const std::array<bool, 4>* waterSidesOverride) {
    BlueprintParser::Layout layout;
    if (!BlueprintParser::deserializeLayoutFromString(layout, jsonText)) {
        return false;
    }

    applyLoadedLayout(std::move(layout), gridWidthOverride, gridHeightOverride,
                      northIOOverride, westIOOverride, regionOverride, waterSidesOverride);
    return true;
}

BlueprintParser::Layout OptimizerSession::buildExportLayout() {
    refreshRoutesPreservingValid(*this);
    rebuildConnectedNodeIdsFromNets(nodes, nets);
    updateBestStatesFromCurrent(/*syncSamePlacement=*/true);

    BlueprintParser::Layout outLayout;
    outLayout.nodes = nodes;
    outLayout.nets = nets;
    outLayout.ioLines = ioLineConfig;
    outLayout.optimizerState = makeOptimizerStateMetadata(sa);
    return outLayout;
}

bool OptimizerSession::saveLayout(const std::string& path) {
    return BlueprintParser::saveLayout(buildExportLayout(), path);
}

bool OptimizerSession::saveLayoutToJson(std::string& outJson, int indent) {
    return BlueprintParser::serializeLayoutToString(buildExportLayout(), outJson, indent);
}

void OptimizerSession::preparePylonsBeforeStart() {
    runPylonsAdded_ = 0;
    if (!autoManagePylons) return;

    const std::vector<FacilityNode> preOptNodes = nodes;
    const int added = PylonManager::bootstrapForStarvation(nodes, grid, &ioLineConfig);
    if (added > 0) {
        runPylonsAdded_ = added;
        sa.setPendingSnapshot(preOptNodes, &nets);
        routingDirty = true;
        updateRoutes(true);
    }
}

void OptimizerSession::startSingleThread(const CompactorSA::SAConfig& cfg) {
    stopAndJoin();
    sa.config = cfg;
    sa.temperature = cfg.initialTemp;
    preparePylonsBeforeStart();
    if (randomSeed >= 0) sa.seedRng(static_cast<uint32_t>(randomSeed));
    runStartTime_ = std::chrono::steady_clock::now();
    phase = "sa";
    sa.start();
    wasRunning_ = true;
}

void OptimizerSession::startParallel(const CompactorSA::SAConfig& cfg, int threads, int maxIter) {
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
    (void)threads;
    maxIterations = maxIter;
    startSingleThread(cfg);
    return;
#else
    stopAndJoin();
    mt.clearAbort();
    sa.config = cfg;
    sa.temperature = cfg.initialTemp;
    threadCount = std::max(1, threads);
    maxIterations = maxIter;
    preparePylonsBeforeStart();

    const int effectiveSteps = (maxIter > 0) ? maxIter : Defaults::DEFAULT_MT_MAX_ITERATIONS;
    runStartTime_ = std::chrono::steady_clock::now();
    phase = "sa";
    mtLaunched_.store(true, std::memory_order_release);
    wasRunning_ = true;

    const int seed = randomSeed;
    mtRunnerThread_ = std::thread([this, threadsToRun = threadCount, effectiveSteps, seed]() {
        mt.runParallel(sa, threadsToRun, effectiveSteps, seed);
        mtLaunched_.store(false, std::memory_order_release);
    });
#endif
}

bool OptimizerSession::isParallelRunning() const noexcept {
    return mtLaunched_.load(std::memory_order_acquire) || mt.isRunning();
}

int OptimizerSession::progressPercent() const {
    if (phase == "done") return 100;
    if (phase == "finalize") return 99;
    if (phase != "sa") return 0;
    if (budgetMs > 0 && runStartTime_.time_since_epoch().count() > 0) {
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - runStartTime_).count();
        return std::clamp(static_cast<int>(elapsed * 100 / budgetMs), 0, 99);
    }
    int expected = maxIterations;
    if (expected <= 0) {
        const double coolingSteps = std::log(static_cast<double>(sa.config.minTemperature) /
                                             std::max(1e-6, static_cast<double>(sa.config.initialTemp)))
                                  / std::log(std::min(0.999999, static_cast<double>(sa.config.coolingRate)));
        expected = std::max(1, static_cast<int>(std::ceil(coolingSteps)));
        if (isParallelRunning()) expected = std::min(expected, Defaults::DEFAULT_MT_MAX_ITERATIONS);
    }
    return std::clamp(static_cast<int>(static_cast<double>(sa.iterationCount.load()) * 100.0 / expected), 0, 99);
}

bool OptimizerSession::stepOptimization(int batchSteps, bool syncDisplayState) {
    bool shrunk = false;

    const bool budgetExceeded =
        budgetMs > 0 &&
        runStartTime_.time_since_epoch().count() > 0 &&
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - runStartTime_).count() >= budgetMs;

    if (sa.isRunning) {
        if (budgetExceeded) {
            sa.stopAndRestoreBest();
            return false;
        }
        int steps = std::max(0, batchSteps);
        if (maxIterations > 0) {
            const int remaining = maxIterations - sa.iterationCount.load();
            if (remaining <= 0) {
                sa.stopAndRestoreBest();
                steps = 0;
            } else {
                steps = std::min(steps, remaining);
            }
        }

        if (sa.isRunning && steps > 0) {
            sa.runBatch(steps);
            if (maxIterations > 0 && sa.iterationCount.load() >= maxIterations && sa.isRunning) {
                sa.stopAndRestoreBest();
            }
        }

        if (syncDisplayState) {
            sa.getLatestState(nodes, routedNets, &nets);
            routingDirty = false;
        }

        if (autoShrink && sa.isRunning) {
            shrunk = tryAutoShrinkStep(sa, grid);
            if (!shrunk && enableLP) {
                shrunk = sa.tryLPCompactionStep(/*allowShrinkGrid=*/true,
                                                Defaults::AUTO_SHRINK_MIN_GRID_SIZE,
                                                Defaults::LP_IN_PROGRESS_COOLDOWN);
            }
            if (shrunk && syncDisplayState) {
                sa.getLatestState(nodes, routedNets, &nets);
                routingDirty = false;
            }
        }
    } else if (isParallelRunning()) {
        if (budgetExceeded) {
            mt.stop();
            return false;
        }
        if (syncDisplayState) {
            sa.getLatestState(nodes, routedNets, &nets);
            routingDirty = false;
        }

        if (autoShrink) {
            shrunk = tryAutoShrinkStep(sa, grid);
            if (!shrunk && enableLP) {
                shrunk = sa.tryLPCompactionStep(/*allowShrinkGrid=*/true,
                                                Defaults::AUTO_SHRINK_MIN_GRID_SIZE,
                                                Defaults::LP_IN_PROGRESS_COOLDOWN);
            }
            if (shrunk && syncDisplayState) {
                sa.getLatestState(nodes, routedNets, &nets);
                routingDirty = false;
            }
        }
    }

    return shrunk;
}

bool OptimizerSession::pollOptimizationFinished(FinishSummary* outSummary) {
    if (!wasRunning_ || isOptimizing()) {
        return false;
    }

    FinishSummary summary = finishOptimization();
    if (outSummary) {
        *outSummary = summary;
    }
    return true;
}

FinishSummary OptimizerSession::finishOptimization() {
    FinishSummary summary;
    wasRunning_ = false;
    phase = "finalize";

    if (mtRunnerThread_.joinable()) {
        mtRunnerThread_.join();
    }
    mtLaunched_.store(false, std::memory_order_release);

    if (sa.hasBestValidState()) {
        summary.appliedBestValid = applyBestValidState(
            sa, grid, nodes, nets, /*recalculateRouting=*/false, sa.config.enableDynamicPorts);
    } else {
        sa.getLatestState(nodes, routedNets, &nets);
        if (sa.currentState.gridW > 0 && sa.currentState.gridH > 0) {
            grid.width = sa.currentState.gridW;
            grid.height = sa.currentState.gridH;
        }
    }

    // Final auto-shrink pass from the restored valid state (shared by CLI and GUI)
    if (autoShrink && sa.currentState.isValid()) {
        while (tryAutoShrinkStep(sa, grid)) {
        }
        nodes = sa.currentState.nodes;
        if (!sa.currentState.nets.empty()) {
            nets = sa.currentState.nets;
        }
    }

    applyLPAndFinalize(summary);
    phase = "done";
    return summary;
}

void OptimizerSession::applyLPAndFinalize(FinishSummary& summary) {
    // Always establish exact uncached routing and committed ports before pylon/LP passes,
    // without regressing an already-verified valid SA routing if net-ordering differs.
    refreshRoutesPreservingValid(*this);

    summary.pylonsAdded = runPylonsAdded_;
    runPylonsAdded_ = 0;
    bool pylonsAdjusted = (summary.pylonsAdded > 0);

    auto makeRouteOpts = [&]() {
        RouterOptions routeOpts;
        routeOpts.bendWeight = static_cast<float>(sa.config.zeta);
        routeOpts.enableDynamicPorts = sa.config.enableDynamicPorts;
        routeOpts.netOrderingMode = NetOrderingMode::AdaptiveFailFirst;
        routeOpts.maxFailFirstRetries = 2;
        return routeOpts;
    };

    auto syncAfterPylonChange = [&]() {
        refreshRoutesPreservingValid(*this, routedNets);
        if (autoShrink && sa.currentState.isValid()) {
            bool shrunkAny = false;
            while (tryAutoShrinkStep(sa, grid)) {
                shrunkAny = true;
            }
            if (shrunkAny) {
                nodes = sa.currentState.nodes;
                refreshRoutesPreservingValid(*this);
            }
        }
    };

    if (autoManagePylons) {
        if (sa.currentState.curPowerPenalty > 0) {
            const int added = PylonManager::repairStarvation(
                nodes, nets, grid, &ioLineConfig, makeRouteOpts(), &routedNets,
                /*allowGridExpand=*/false);
            if (added > 0) {
                summary.pylonsAdded += added;
                pylonsAdjusted = true;
                syncAfterPylonChange();
            }
        }

        if (sa.currentState.curPowerPenalty == 0 &&
            sa.currentState.curOverlap == 0 &&
            sa.currentState.curOOB == 0) {
            const int removed = PylonManager::pruneExcessPylons(
                nodes, nets, grid, &ioLineConfig, makeRouteOpts(), &routedNets);
            if (removed > 0) {
                summary.pylonsRemoved += removed;
                pylonsAdjusted = true;
                syncAfterPylonChange();
            }
        }
    }

    auto runLPPass = [&](bool allowMarkSkipped) -> bool {
        if (!enableLP) return false;
        const bool hadValidBeforeLP = sa.currentState.isValid();
        const int overlap = sa.calcOverlapArea();
        const int oob = grid.calcOutOfBoundsPenalty(nodes, &ioLineConfig);
        if (overlap != 0 || oob != 0) {
            if (allowMarkSkipped) summary.lpSkippedInvalid = true;
            return false;
        }

        std::vector<FacilityNode> preLPNodes = nodes;
        std::vector<LogicNet> preLPNets = nets;
        std::vector<RoutedNet> preLPRoutes;
        if (hadValidBeforeLP) {
            preLPRoutes = routedNets;
        }
        const int preLPGridW = grid.width;
        const int preLPGridH = grid.height;

        CompactorLP::Options lpOpts;
        lpOpts.initialRoutes = hadValidBeforeLP ? &routedNets : nullptr;
        lpOpts.ioLineConfig = &ioLineConfig;
        lpOpts.gridW = grid.width;
        lpOpts.gridH = grid.height;
        lpOpts.minGridSize = Defaults::AUTO_SHRINK_MIN_GRID_SIZE;
        lpOpts.allowShrinkGrid = autoShrink;
        lpOpts.bendWeight = static_cast<float>(sa.config.zeta);
        lpOpts.enableDynamicPorts = sa.config.enableDynamicPorts;
        lpOpts.alpha = sa.config.alpha;
        lpOpts.zeta = sa.config.zeta;
        lpOpts.mode = CompactorLP::Mode::FullFinal;

        const auto lpRes = CompactorLP::compact(nodes, nets, lpOpts);
        if (!lpRes.improved || !lpRes.valid) {
            return false;
        }

        int passAreaSaved = 0;
        if (autoShrink) {
            const int preArea = preLPGridW * preLPGridH;
            grid.width = std::clamp(lpRes.gridW, FixedOutlineGrid::MIN_DIMENSION, FixedOutlineGrid::MAX_DIMENSION);
            grid.height = std::clamp(lpRes.gridH, FixedOutlineGrid::MIN_DIMENSION, FixedOutlineGrid::MAX_DIMENSION);
            passAreaSaved = std::max(0, preArea - (grid.width * grid.height));
        }

        // Re-verify exact uncached routing and write back dynamic ports,
        // preserving LP's verified routing if net-ordering differs.
        refreshRoutesPreservingValid(*this, lpRes.routes);

        // Prevent LP compaction + port commit from ever invalidating an already valid layout.
        if (hadValidBeforeLP && !sa.currentState.isValid()) {
            DEBUG_LOG("SESSION", "LP compaction invalidated layout; restoring pre-LP valid state");
            nodes = std::move(preLPNodes);
            nets = std::move(preLPNets);
            grid.width = preLPGridW;
            grid.height = preLPGridH;
            if (!summary.lpApplied) {
                summary.lpReverted = true;
            }
            refreshRoutesPreservingValid(*this, std::move(preLPRoutes));
            return false;
        }

        summary.lpApplied = true;
        summary.lpLinesFolded += lpRes.linesFolded;
        summary.lpAreaSaved += passAreaSaved;
        return true;
    };

    const bool lpImprovedFirst = runLPPass(/*allowMarkSkipped=*/true);

    // Follow-up prune + LP pass when compaction pulled facilities close enough to drop another pylon.
    if (autoManagePylons && lpImprovedFirst && sa.currentState.isValid()) {
        const int postLPRemoved = PylonManager::pruneExcessPylons(
            nodes, nets, grid, &ioLineConfig, makeRouteOpts(), &routedNets);
        if (postLPRemoved > 0) {
            summary.pylonsRemoved += postLPRemoved;
            pylonsAdjusted = true;
            syncAfterPylonChange();
            (void)runLPPass(/*allowMarkSkipped=*/false);
        }
    }

    if ((summary.lpApplied || pylonsAdjusted) && sa.currentState.isValid()) {
        sa.bestValidState = sa.currentState;
        if (sa.bestState.nodes.empty() || sa.currentState.energy < sa.bestState.energy) {
            sa.bestState = sa.currentState;
        }
    } else {
        updateBestStatesFromCurrent(/*syncSamePlacement=*/true);
    }
    sa.recordCurrentValidParetoPoint();
}

void OptimizerSession::updateBestStatesFromCurrent(bool syncSamePlacement) {
    if (sa.currentState.isValid()) {
        bool updateValid = sa.bestValidState.nodes.empty();
        if (!updateValid) {
            const int curArea = sa.currentState.gridW * sa.currentState.gridH;
            const int bestArea = sa.bestValidState.gridW * sa.bestValidState.gridH;
            if (curArea < bestArea ||
                (curArea == bestArea && sa.currentState.energy <= sa.bestValidState.energy) ||
                (syncSamePlacement && samePlacementAndGrid(sa.currentState, sa.bestValidState))) {
                updateValid = true;
            }
        }
        if (updateValid) {
            sa.bestValidState = sa.currentState;
        }
    }

    if (sa.bestState.nodes.empty() || sa.currentState.energy < sa.bestState.energy) {
        sa.bestState = sa.currentState;
    }
}

void OptimizerSession::stopOptimization() {
    wasRunning_ = false;
    runPylonsAdded_ = 0;
    phase = "idle";
    stopAndJoin();

    if (sa.hasBestValidState()) {
        const bool currentInvalid = !sa.currentState.isValid();
        const bool gridMismatch = (grid.width != sa.bestValidState.gridW ||
                                   grid.height != sa.bestValidState.gridH);
        if (currentInvalid && gridMismatch) {
            applyBestValid();
            return;
        }
    }

    sa.getLatestState(nodes, routedNets, &nets);
    if (sa.currentState.gridW > 0 && sa.currentState.gridH > 0) {
        grid.width = sa.currentState.gridW;
        grid.height = sa.currentState.gridH;
    }
    routingDirty = true;
    updateRoutes(true);
    commitRoutedPorts();
}

bool OptimizerSession::applyBestValid() {
    stopAndJoin();
    if (!applyBestValidState(sa, grid, nodes, nets, /*recalculateRouting=*/false, sa.config.enableDynamicPorts)) {
        return false;
    }

    refreshRoutesPreservingValid(*this);
    updateBestStatesFromCurrent(/*syncSamePlacement=*/true);
    return true;
}

void OptimizerSession::reset() {
    stopAndJoin();
    phase = "idle";
    sa.reset();
    sa.getLatestState(nodes, routedNets, &nets);
    routingDirty = true;
    updateRoutes(true);
}

void OptimizerSession::undo() {
    stopAndJoin();
    sa.restoreSnapshot();
    sa.getLatestState(nodes, routedNets, &nets);
    routingDirty = true;
    updateRoutes(true);
}

void OptimizerSession::stopAndJoin() {
    sa.stop();
    mt.stopAndWait();
    if (mtRunnerThread_.joinable()) {
        mtRunnerThread_.join();
    }
    mtLaunched_.store(false, std::memory_order_release);
}

} // namespace OptimizerHelpers
