/**
 * @file StateHelpers.cpp
 * @brief Shared optimizer session, state management, and validation utilities for CLI and GUI.
 */

#include "optimizer/StateHelpers.h"
#include "optimizer/CompactorLP.h"
#include "optimizer/Router.h"
#include "core/Debug.h"
#include "core/GameData.h"
#include <algorithm>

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
    if (a.gridW != b.gridW || a.gridH != b.gridH || a.nodes.size() != b.nodes.size()) {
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
    return true;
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
                         const std::vector<LogicNet>& nets,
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
    sa.currentState = sa.bestValidState;
    
    if (sa.bestValidState.gridW > 0 && sa.bestValidState.gridH > 0) {
        grid.width = sa.bestValidState.gridW;
        grid.height = sa.bestValidState.gridH;
    }
    
    if (recalculateRouting) {
        auto routedNets = Router::routeAll(nodes, nets, grid.width, grid.height,
                                           static_cast<float>(sa.config.zeta), enableDynamicPorts);
        sa.syncState(nodes, routedNets);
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
        sa.grid && sa.nets && !sa.bestValidState.nodes.empty()) {
        
        const int gridW = sa.bestValidState.gridW > 0 ? sa.bestValidState.gridW : sa.grid->width;
        const int gridH = sa.bestValidState.gridH > 0 ? sa.bestValidState.gridH : sa.grid->height;
        
        auto routes = Router::routeAll(sa.bestValidState.nodes, *sa.nets, gridW, gridH,
                                       static_cast<float>(sa.config.zeta),
                                       sa.config.enableDynamicPorts);
        int actualUnrouted = static_cast<int>(sa.nets->size());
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
        sa.syncState(nodes, routedNets);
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
    routingDirty = true;
    updateRoutes(true);
    commitRoutedPorts();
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

int OptimizerSession::addFacility(const std::string& typeId, int gx, int gy) {
    stopAndJoin();

    FacilityNode newNode;
    int maxId = -1;
    for (const auto& n : nodes) {
        if (n.id > maxId) maxId = n.id;
    }
    newNode.id = maxId + 1;
    newNode.typeId = typeId;
    newNode.x = gx;
    newNode.y = gy;
    if (const auto* ft = GameData::instance().getFacilityType(typeId)) {
        newNode.baseW = ft->gridW;
        newNode.baseH = ft->gridH;
    }
    nodes.push_back(newNode);
    refreshOptimizer(/*clearBestStates=*/true);
    return newNode.id;
}

bool OptimizerSession::moveFacility(int nodeId, int gx, int gy) {
    if (isOptimizing()) return false;
    for (auto& n : nodes) {
        if (n.id == nodeId) {
            if (n.x == gx && n.y == gy) return false;
            n.x = gx;
            n.y = gy;
            n.invalidatePortCache();
            sa.syncState(nodes);
            routingDirty = true;
            return true;
        }
    }
    return false;
}

bool OptimizerSession::rotateFacility(int nodeId) {
    for (auto& n : nodes) {
        if (n.id == nodeId) {
            stopAndJoin();
            n.rotation = (n.rotation + 90) % 360;
            n.invalidatePortCache();
            refreshOptimizer(/*clearBestStates=*/false);
            return true;
        }
    }
    return false;
}

bool OptimizerSession::removeFacility(int nodeId) {
    auto it = std::find_if(nodes.begin(), nodes.end(),
                           [nodeId](const FacilityNode& n) { return n.id == nodeId; });
    if (it == nodes.end()) return false;

    stopAndJoin();
    nets.erase(std::remove_if(nets.begin(), nets.end(),
        [nodeId](const LogicNet& net) { return net.srcId == nodeId || net.dstId == nodeId; }
    ), nets.end());
    nodes.erase(it);

    for (auto& n : nodes) {
        n.connectedNodeIds.erase(
            std::remove(n.connectedNodeIds.begin(), n.connectedNodeIds.end(), nodeId),
            n.connectedNodeIds.end());
    }

    refreshOptimizer(/*clearBestStates=*/true);
    return true;
}

bool OptimizerSession::addConnection(int srcNodeId, int srcPortIdx, int dstNodeId, int dstPortIdx) {
    if (srcNodeId == dstNodeId || srcPortIdx < 0 || dstPortIdx < 0) return false;

    FacilityNode* srcNode = nullptr;
    FacilityNode* dstNode = nullptr;
    for (auto& n : nodes) {
        if (n.id == srcNodeId) srcNode = &n;
        if (n.id == dstNodeId) dstNode = &n;
    }
    if (!srcNode || !dstNode) return false;

    const auto srcOutputs = srcNode->getWorldOutputs();
    const auto dstInputs = dstNode->getWorldInputs();
    if (srcPortIdx >= static_cast<int>(srcOutputs.size()) ||
        dstPortIdx >= static_cast<int>(dstInputs.size())) {
        return false;
    }

    const TransportKind srcKind = srcOutputs[srcPortIdx].kind;
    const TransportKind dstKind = dstInputs[dstPortIdx].kind;
    if (srcKind != dstKind) {
        return false;
    }

    for (const auto& net : nets) {
        if ((net.srcId == srcNodeId && net.srcPortIdx == srcPortIdx) ||
            (net.dstId == dstNodeId && net.dstPortIdx == dstPortIdx)) {
            return false;
        }
    }

    stopAndJoin();
    LogicNet newNet;
    newNet.srcId = srcNodeId;
    newNet.dstId = dstNodeId;
    newNet.srcPortIdx = srcPortIdx;
    newNet.dstPortIdx = dstPortIdx;
    newNet.transport = srcKind;
    newNet.itemId = (srcKind == TransportKind::Pipe) ? "manual_pipe_link" : "manual_link";

    const auto& gd = GameData::instance();
    const auto* srcRecipe = gd.getRecipe(srcNode->recipeId);
    const auto* dstRecipe = gd.getRecipe(dstNode->recipeId);
    if (srcRecipe && dstRecipe) {
        for (const auto& out : srcRecipe->outputs) {
            if ((srcKind == TransportKind::Pipe) != gd.isPipedItem(out.itemId)) continue;
            bool found = false;
            for (const auto& in : dstRecipe->inputs) {
                if (in.itemId == out.itemId) {
                    newNet.itemId = out.itemId;
                    found = true;
                    break;
                }
            }
            if (found) break;
        }
    }

    nets.push_back(std::move(newNet));
    srcNode->connectedNodeIds.push_back(dstNodeId);
    dstNode->connectedNodeIds.push_back(srcNodeId);
    refreshOptimizer(/*clearBestStates=*/true);
    return true;
}

bool OptimizerSession::removeConnectionsOnPort(int nodeId, int portIdx, bool isOutput) {
    std::vector<LogicNet> toDelete;
    auto it = std::remove_if(nets.begin(), nets.end(), [&](const LogicNet& net) {
        const bool match = isOutput
            ? (net.srcId == nodeId && net.srcPortIdx == portIdx)
            : (net.dstId == nodeId && net.dstPortIdx == portIdx);
        if (match) toDelete.push_back(net);
        return match;
    });
    if (it == nets.end()) return false;

    stopAndJoin();
    nets.erase(it, nets.end());
    for (const auto& dnet : toDelete) {
        for (auto& node : nodes) {
            if (node.id == dnet.srcId) {
                auto rit = std::find(node.connectedNodeIds.begin(), node.connectedNodeIds.end(), dnet.dstId);
                if (rit != node.connectedNodeIds.end()) node.connectedNodeIds.erase(rit);
            }
            if (node.id == dnet.dstId) {
                auto rit = std::find(node.connectedNodeIds.begin(), node.connectedNodeIds.end(), dnet.srcId);
                if (rit != node.connectedNodeIds.end()) node.connectedNodeIds.erase(rit);
            }
        }
    }

    refreshOptimizer(/*clearBestStates=*/true);
    return true;
}

bool OptimizerSession::addConduitLink(int inletNodeId, int outletNodeId) {
    if (inletNodeId == outletNodeId) return false;

    FacilityNode* srcNode = nullptr;
    FacilityNode* dstNode = nullptr;
    for (auto& n : nodes) {
        if (n.id == inletNodeId) srcNode = &n;
        if (n.id == outletNodeId) dstNode = &n;
    }
    if (!srcNode || !dstNode) return false;
    if (!canPairConduits(srcNode->typeId, dstNode->typeId)) return false;

    for (const auto& net : nets) {
        if (net.transport != TransportKind::UndergroundConduit) continue;
        if (net.srcId == inletNodeId || net.dstId == inletNodeId ||
            net.srcId == outletNodeId || net.dstId == outletNodeId) {
            return false;
        }
    }

    stopAndJoin();
    LogicNet newNet;
    newNet.srcId = inletNodeId;
    newNet.dstId = outletNodeId;
    newNet.srcPortIdx = -1;
    newNet.dstPortIdx = -1;
    newNet.transport = TransportKind::UndergroundConduit;
    newNet.itemId = "underground_conduit";

    nets.push_back(std::move(newNet));
    srcNode->connectedNodeIds.push_back(outletNodeId);
    dstNode->connectedNodeIds.push_back(inletNodeId);
    refreshOptimizer(/*clearBestStates=*/true);
    return true;
}

bool OptimizerSession::removeConduitLinksForNode(int nodeId) {
    std::vector<LogicNet> toDelete;
    auto it = std::remove_if(nets.begin(), nets.end(), [&](const LogicNet& net) {
        const bool match = (net.transport == TransportKind::UndergroundConduit) &&
                           (net.srcId == nodeId || net.dstId == nodeId);
        if (match) toDelete.push_back(net);
        return match;
    });
    if (it == nets.end()) return false;

    stopAndJoin();
    nets.erase(it, nets.end());
    for (const auto& dnet : toDelete) {
        for (auto& node : nodes) {
            if (node.id == dnet.srcId) {
                auto rit = std::find(node.connectedNodeIds.begin(), node.connectedNodeIds.end(), dnet.dstId);
                if (rit != node.connectedNodeIds.end()) node.connectedNodeIds.erase(rit);
            }
            if (node.id == dnet.dstId) {
                auto rit = std::find(node.connectedNodeIds.begin(), node.connectedNodeIds.end(), dnet.srcId);
                if (rit != node.connectedNodeIds.end()) node.connectedNodeIds.erase(rit);
            }
        }
    }

    refreshOptimizer(/*clearBestStates=*/true);
    return true;
}

void OptimizerSession::setIOLineConfig(int northLen, int westLen) {
    ioLineConfig.enabled = true;
    ioLineConfig.lengths[IOLineConfig::DIR_N] = std::clamp(northLen, Defaults::MIN_IO_LENGTH, Defaults::MAX_IO_LENGTH);
    ioLineConfig.lengths[IOLineConfig::DIR_W] = std::clamp(westLen, Defaults::MIN_IO_LENGTH, Defaults::MAX_IO_LENGTH);
    if (!isOptimizing()) {
        sa.refreshState();
        routingDirty = true;
    }
}

void OptimizerSession::setRegionMode(RegionMode mode) {
    ioLineConfig.enabled = true;
    ioLineConfig.region = mode;
    if (!isOptimizing()) {
        refreshOptimizer(/*clearBestStates=*/true);
    }
}

void OptimizerSession::setWolongConfig(const std::array<bool, 4>& waterSides,
                                       int maxBusPorts,
                                       int maxBusSections) {
    ioLineConfig.enabled = true;
    ioLineConfig.waterSides = waterSides;
    ioLineConfig.maxBusPorts = std::max(0, maxBusPorts);
    ioLineConfig.maxBusSections = std::max(0, maxBusSections);
    if (!isOptimizing()) {
        refreshOptimizer(/*clearBestStates=*/true);
    }
}

void OptimizerSession::updateRoutes(bool force) {
    if (!force && !routingDirty) return;
    RouterOptions routeOpts;
    routeOpts.bendWeight = static_cast<float>(sa.config.zeta);
    routeOpts.enableDynamicPorts = sa.config.enableDynamicPorts;
    routeOpts.netOrderingMode = NetOrderingMode::AdaptiveFailFirst;
    routeOpts.maxFailFirstRetries = 2;
    routedNets = Router::routeAll(nodes, nets, grid.width, grid.height, routeOpts);
    sa.syncState(nodes, routedNets);
    routingDirty = false;
}

bool OptimizerSession::commitRoutedPorts() {
    bool portChanged = false;
    for (const auto& rNet : routedNets) {
        if (rNet.success &&
            rNet.netIdx >= 0 && rNet.netIdx < static_cast<int>(nets.size()) &&
            rNet.srcPortIdx >= 0 && rNet.dstPortIdx >= 0) {
            if (nets[rNet.netIdx].srcPortIdx != rNet.srcPortIdx ||
                nets[rNet.netIdx].dstPortIdx != rNet.dstPortIdx) {
                nets[rNet.netIdx].srcPortIdx = rNet.srcPortIdx;
                nets[rNet.netIdx].dstPortIdx = rNet.dstPortIdx;
                portChanged = true;
            }
        }
    }
    if (portChanged) {
        routingDirty = true;
        updateRoutes(true);
    }
    return portChanged;
}

void OptimizerSession::refreshOptimizer(bool clearBestStates) {
    stopAndJoin();

    CompactorSA::LayoutState savedBest;
    CompactorSA::LayoutState savedBestValid;
    if (!clearBestStates) {
        savedBest = sa.bestState;
        savedBestValid = sa.bestValidState;
    }

    sa.init(nodes, nets, grid, &ioLineConfig);

    if (!clearBestStates) {
        sa.bestState = std::move(savedBest);
        sa.bestValidState = std::move(savedBestValid);
    }

    routingDirty = true;
    updateRoutes(true);
}

void OptimizerSession::setGridDimensions(int width, int height, bool reheatIfRunning) {
    const int clampedW = std::clamp(width, FixedOutlineGrid::MIN_DIMENSION, FixedOutlineGrid::MAX_DIMENSION);
    const int clampedH = std::clamp(height, FixedOutlineGrid::MIN_DIMENSION, FixedOutlineGrid::MAX_DIMENSION);

    const bool running = isOptimizing();
    sa.setGridDimensionsThreadSafe(clampedW, clampedH, reheatIfRunning && running);
    if (!running) {
        sa.syncState(nodes, routedNets);
    }
    routingDirty = true;
}

void OptimizerSession::startSingleThread(const CompactorSA::SAConfig& cfg) {
    stopAndJoin();
    sa.config = cfg;
    sa.temperature = cfg.initialTemp;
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

    const int effectiveSteps = (maxIter > 0) ? maxIter : Defaults::DEFAULT_MT_MAX_ITERATIONS;
    mtLaunched_.store(true, std::memory_order_release);
    wasRunning_ = true;

    mtRunnerThread_ = std::thread([this, threadsToRun = threadCount, effectiveSteps]() {
        mt.runParallel(sa, threadsToRun, effectiveSteps);
        mtLaunched_.store(false, std::memory_order_release);
    });
#endif
}

bool OptimizerSession::isParallelRunning() const noexcept {
    return mtLaunched_.load(std::memory_order_acquire) || mt.isRunning();
}

bool OptimizerSession::stepOptimization(int batchSteps, bool syncDisplayState) {
    bool shrunk = false;

    if (sa.isRunning) {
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
            sa.getLatestState(nodes, routedNets);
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
                sa.getLatestState(nodes, routedNets);
                routingDirty = false;
            }
        }
    } else if (isParallelRunning()) {
        if (syncDisplayState) {
            sa.getLatestState(nodes, routedNets);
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
                sa.getLatestState(nodes, routedNets);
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

    if (mtRunnerThread_.joinable()) {
        mtRunnerThread_.join();
    }
    mtLaunched_.store(false, std::memory_order_release);

    if (sa.hasBestValidState()) {
        summary.appliedBestValid = applyBestValidState(
            sa, grid, nodes, nets, /*recalculateRouting=*/false, sa.config.enableDynamicPorts);
    } else {
        sa.getLatestState(nodes, routedNets);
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
    }

    applyLPAndFinalize(summary);
    return summary;
}

void OptimizerSession::applyLPAndFinalize(FinishSummary& summary) {
    // Always establish exact uncached routing and committed ports before LP compaction,
    // without regressing an already-verified valid SA routing if net-ordering differs.
    std::vector<RoutedNet> preservedValidRoutes;
    if (sa.currentState.isValid() && sa.currentState.routing.size() == nets.size()) {
        preservedValidRoutes = sa.currentState.routing;
    }
    routingDirty = true;
    updateRoutes(true);
    commitRoutedPorts();
    if (!sa.currentState.isValid() && !preservedValidRoutes.empty()) {
        const auto check = Router::verifyRouting(nodes, nets, preservedValidRoutes,
                                                 grid.width, grid.height, sa.config.enableDynamicPorts);
        if (check.valid && check.verifiedSuccessCount == static_cast<int>(nets.size())) {
            routedNets = std::move(preservedValidRoutes);
            for (const auto& rNet : routedNets) {
                if (rNet.success &&
                    rNet.netIdx >= 0 && rNet.netIdx < static_cast<int>(nets.size()) &&
                    rNet.srcPortIdx >= 0 && rNet.dstPortIdx >= 0) {
                    nets[rNet.netIdx].srcPortIdx = rNet.srcPortIdx;
                    nets[rNet.netIdx].dstPortIdx = rNet.dstPortIdx;
                }
            }
            sa.syncState(nodes, routedNets);
        }
    }

    const bool hadValidBeforeLP = sa.currentState.isValid();
    std::vector<FacilityNode> preLPNodes;
    std::vector<LogicNet> preLPNets;
    const int preLPGridW = grid.width;
    const int preLPGridH = grid.height;

    if (enableLP) {
        const int overlap = sa.calcOverlapArea();
        const int oob = grid.calcOutOfBoundsPenalty(nodes, &ioLineConfig);
        if (overlap == 0 && oob == 0) {
            preLPNodes = nodes;
            preLPNets = nets;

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
            if (lpRes.improved && lpRes.valid) {
                summary.lpApplied = true;
                summary.lpLinesFolded = lpRes.linesFolded;

                if (autoShrink) {
                    const int preArea = preLPGridW * preLPGridH;
                    grid.width = std::clamp(lpRes.gridW, FixedOutlineGrid::MIN_DIMENSION, FixedOutlineGrid::MAX_DIMENSION);
                    grid.height = std::clamp(lpRes.gridH, FixedOutlineGrid::MIN_DIMENSION, FixedOutlineGrid::MAX_DIMENSION);
                    summary.lpAreaSaved = std::max(0, preArea - (grid.width * grid.height));
                }

                // Re-verify exact uncached routing and write back dynamic ports.
                routingDirty = true;
                updateRoutes(true);
                commitRoutedPorts();
            }
        } else {
            summary.lpSkippedInvalid = true;
        }
    }

    // Prevent LP compaction + port commit from ever invalidating an already valid layout.
    if (summary.lpApplied && hadValidBeforeLP && !sa.currentState.isValid()) {
        DEBUG_LOG("SESSION", "LP compaction invalidated layout; restoring pre-LP valid state");
        nodes = std::move(preLPNodes);
        nets = std::move(preLPNets);
        grid.width = preLPGridW;
        grid.height = preLPGridH;
        summary.lpApplied = false;
        summary.lpReverted = true;
        summary.lpAreaSaved = 0;
        summary.lpLinesFolded = 0;

        routingDirty = true;
        updateRoutes(true);
        commitRoutedPorts();
    }

    if (summary.lpApplied && sa.currentState.isValid()) {
        sa.bestValidState = sa.currentState;
        if (sa.bestState.nodes.empty() || sa.currentState.energy < sa.bestState.energy) {
            sa.bestState = sa.currentState;
        }
    } else {
        updateBestStatesFromCurrent(/*syncSamePlacement=*/true);
    }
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

    sa.getLatestState(nodes, routedNets);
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

    routingDirty = true;
    updateRoutes(true);
    commitRoutedPorts();
    updateBestStatesFromCurrent(/*syncSamePlacement=*/true);
    return true;
}

void OptimizerSession::reset() {
    stopAndJoin();
    sa.reset();
    sa.getLatestState(nodes, routedNets);
    routingDirty = true;
    updateRoutes(true);
}

void OptimizerSession::undo() {
    stopAndJoin();
    sa.restoreSnapshot();
    sa.getLatestState(nodes, routedNets);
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
