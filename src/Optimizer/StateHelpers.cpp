/**
 * @file StateHelpers.cpp
 * @brief Optimizer state management and validation utilities
 */

#include "StateHelpers.h"
#include "Router.h"
#include "../Core/Debug.h"
#include "../Core/GameData.h"
#include <algorithm>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>

namespace {

struct PairHash {
    std::size_t operator()(const std::pair<int, int>& p) const {
        std::size_t h1 = std::hash<int>{}(p.first);
        std::size_t h2 = std::hash<int>{}(p.second);
        return h1 ^ (h2 << 1);
    }
};

int sumRouteIntersections(const std::vector<RoutedNet>& routes) {
    int total = 0;
    for (const auto& r : routes) {
        if (!r.success) continue;
        total += r.intersections;
    }
    return total;
}

std::vector<FacilityNode> buildAutoBridgeNodes(const std::vector<RoutedNet>& routes,
                                               const std::vector<FacilityNode>& existingNodes) {
    std::unordered_map<std::pair<int, int>, uint8_t, PairHash> orientAtCell;
    orientAtCell.reserve(routes.size() * 16 + 1);

    for (const auto& route : routes) {
        if (!route.success || route.path.size() < 3) continue;
        for (size_t i = 1; i + 1 < route.path.size(); ++i) {
            const int curX = route.path[i].x;
            const int curY = route.path[i].y;
            const int prevX = route.path[i - 1].x;
            const int dir = (curX != prevX) ? 1 : 2;
            auto& flags = orientAtCell[{curX, curY}];
            if (dir == 1) flags |= 0x1; // horizontal
            if (dir == 2) flags |= 0x2; // vertical
        }
    }

    std::unordered_set<std::pair<int, int>, PairHash> existingBridgeCells;
    existingBridgeCells.reserve(existingNodes.size());
    int minExistingId = 0;
    for (const auto& node : existingNodes) {
        minExistingId = std::min(minExistingId, node.id);
        if (isBridgeType(node.typeId)) {
            existingBridgeCells.insert({node.x, node.y});
        }
    }

    std::vector<std::pair<int, int>> bridgeCells;
    bridgeCells.reserve(orientAtCell.size());
    for (const auto& [cell, flags] : orientAtCell) {
        if ((flags & 0x3) != 0x3) continue;
        if (existingBridgeCells.count(cell)) continue;
        bridgeCells.push_back(cell);
    }

    std::sort(bridgeCells.begin(), bridgeCells.end(), [](const auto& a, const auto& b) {
        if (a.second != b.second) return a.second < b.second;
        return a.first < b.first;
    });

    std::vector<FacilityNode> bridges;
    bridges.reserve(bridgeCells.size());
    int nextId = minExistingId - 1;
    for (const auto& [x, y] : bridgeCells) {
        FacilityNode bridge;
        bridge.id = nextId--;
        bridge.typeId = LOG_BRIDGE_ID;
        bridge.baseW = 1;
        bridge.baseH = 1;
        bridge.x = x;
        bridge.y = y;
        bridge.rotation = 0;
        bridges.push_back(std::move(bridge));
    }
    return bridges;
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

int calcOverlapAreaForNodes(const std::vector<FacilityNode>& nodes) {
    int total = 0;
    for (size_t i = 0; i < nodes.size(); ++i) {
        for (size_t j = i + 1; j < nodes.size(); ++j) {
            total += nodes[i].overlapArea(nodes[j]);
        }
    }
    return total;
}

bool tryAutoShrinkStep(CompactorSA& sa,
                       FixedOutlineGrid& grid,
                       int minGridSize,
                       int alternationPeriod) {
    minGridSize = std::max(minGridSize, 1);
    alternationPeriod = std::max(alternationPeriod, 1);
    if (!sa.currentState.isValid()) return false;

    const bool canShrinkW = grid.width > minGridSize;
    const bool canShrinkH = grid.height > minGridSize;
    if (!canShrinkW && !canShrinkH) return false;

    const int originalW = grid.width;
    const int originalH = grid.height;
    const int iter = std::max(0, sa.iterationCount.load());
    const bool preferWidth = ((iter / alternationPeriod) % 2) == 0;

    auto updateBestStates = [&]() {
        if (sa.bestState.nodes.empty() || sa.currentState.energy < sa.bestState.energy) {
            sa.bestState = sa.currentState;
        }

        bool updateValid = sa.bestValidState.nodes.empty();
        if (!updateValid) {
            const int curArea = sa.currentState.gridW * sa.currentState.gridH;
            const int bestArea = sa.bestValidState.gridW * sa.bestValidState.gridH;
            if (curArea < bestArea || (curArea == bestArea && sa.currentState.energy < sa.bestValidState.energy)) {
                updateValid = true;
            }
        }
        if (updateValid) {
            sa.bestValidState = sa.currentState;
        }
    };

    auto tryAxis = [&](bool shrinkWidth) {
        if ((shrinkWidth && !canShrinkW) || (!shrinkWidth && !canShrinkH)) return false;
        grid.width = originalW;
        grid.height = originalH;
        if (shrinkWidth) {
            --grid.width;
        } else {
            --grid.height;
        }

        sa.refreshState();
        if (!sa.currentState.isValid()) return false;

        updateBestStates();
        return true;
    };

    if (tryAxis(preferWidth)) return true;
    if (tryAxis(!preferWidth)) return true;

    grid.width = originalW;
    grid.height = originalH;
    sa.refreshState();
    return false;
}



BlueprintParser::OptimizerStateMetadata makeOptimizerStateMetadata(const CompactorSA& sa) {
    BlueprintParser::OptimizerStateMetadata meta;
    meta.hasState = true;
    meta.currentState = makeStatsFromState(sa.currentState);
    meta.currentRouting = sa.currentState.routing;
    meta.autoBridgeNodes = buildAutoBridgeNodes(meta.currentRouting, sa.currentState.nodes);
    
    if (sa.hasBestValidState()) {
        meta.hasBestValidState = true;
        meta.bestValidState = makeStatsFromState(sa.bestValidState);
        meta.bestValidNodes = sa.bestValidState.nodes;
        meta.bestValidRouting = sa.bestValidState.routing;
        if (!meta.bestValidRouting.empty()) {
            meta.autoBridgeNodes = buildAutoBridgeNodes(meta.bestValidRouting, meta.bestValidNodes);
        }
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
                                          sa.config.zeta, enableDynamicPorts);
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
    
    // VALIDATION check
    if (sa.bestValidState.curUnrouted == 0 && sa.bestValidState.routing.empty() && 
        sa.grid && sa.nets && !sa.bestValidState.nodes.empty()) {
        
        const int gridW = sa.bestValidState.gridW > 0 ? sa.bestValidState.gridW : sa.grid->width;
        const int gridH = sa.bestValidState.gridH > 0 ? sa.bestValidState.gridH : sa.grid->height;
        
        auto routes = Router::routeAll(sa.bestValidState.nodes, *sa.nets, gridW, gridH,
                                      static_cast<float>(sa.config.zeta),
                                      sa.config.enableDynamicPorts);
        int actualUnrouted = (int)sa.nets->size();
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
    
    return true;
}



} // namespace OptimizerHelpers
