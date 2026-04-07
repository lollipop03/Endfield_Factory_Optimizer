/**
 * @file StateHelpers.cpp
 * @brief Optimizer state management and validation utilities
 */

#include "StateHelpers.h"
#include "Router.h"
#include "../Core/Debug.h"

namespace OptimizerHelpers {

BlueprintParser::LayoutStats makeStatsFromState(const CompactorSA::LayoutState& state) {
    BlueprintParser::LayoutStats stats;
    stats.energy = state.energy;
    stats.wireLength = state.curWireLen;
    stats.overlap = state.curOverlap;
    stats.outOfBounds = state.curOOB;
    stats.unrouted = state.curUnrouted;
    stats.bends = state.curBends;
    stats.intersections = 0;  // Intersections forbidden by hard collision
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



BlueprintParser::OptimizerStateMetadata makeOptimizerStateMetadata(const CompactorSA& sa) {
    BlueprintParser::OptimizerStateMetadata meta;
    meta.hasState = true;
    meta.currentState = makeStatsFromState(sa.currentState);
    meta.currentRouting = sa.currentState.routing;
    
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
