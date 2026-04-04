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
    stats.intersections = state.curIntersections;
    stats.powerPenalty = state.curPowerPenalty;
    stats.gridWidth = state.gridW;
    stats.gridHeight = state.gridH;
    stats.isValid = (state.curOverlap == 0 && state.curOOB == 0 &&
                     state.curUnrouted == 0 && state.curPowerPenalty == 0);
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

bool reconcileBestValidState(CompactorSA& sa,
                             FixedOutlineGrid& grid,
                             const std::vector<LogicNet>& nets,
                             bool enableDynamicPorts) {
    if (sa.bestState.nodes.empty()) {
        return false;
    }

    const int bestW = sa.bestGridWidth > 0 ? sa.bestGridWidth : grid.width;
    const int bestH = sa.bestGridHeight > 0 ? sa.bestGridHeight : grid.height;

    auto bestRoutes = Router::routeAll(sa.bestState.nodes, nets, bestW, bestH,
                                       sa.config.zeta, sa.config.eta, enableDynamicPorts);

    int unrouted = 0;
    int bends = 0;
    int intersections = 0;
    for (const auto& r : bestRoutes) {
        if (!r.success) {
            unrouted++;
        } else {
            bends += r.bends;
            intersections += r.intersections;
        }
    }

    const int overlap = calcOverlapAreaForNodes(sa.bestState.nodes);

    const int prevW = grid.width;
    const int prevH = grid.height;
    grid.width = bestW;
    grid.height = bestH;
    const int oob = grid.calcOutOfBoundsPenalty(sa.bestState.nodes);
    grid.width = prevW;
    grid.height = prevH;

    const int wireLen = sa.calcWireLength(sa.bestState.nodes);
    const int power = sa.calcPowerPenalty(sa.bestState.nodes);
    const int64_t energy = (int64_t)sa.config.alpha * wireLen +
                           (int64_t)sa.config.beta * overlap +
                           (int64_t)sa.config.gamma * oob +
                           (int64_t)sa.config.epsilon * unrouted +
                           (int64_t)sa.config.zeta * bends +
                           (int64_t)sa.config.eta * intersections +
                           (int64_t)sa.config.theta * power;

    sa.bestState.routing = bestRoutes;
    sa.bestState.curWireLen = wireLen;
    sa.bestState.curOverlap = overlap;
    sa.bestState.curOOB = oob;
    sa.bestState.curUnrouted = unrouted;
    sa.bestState.curBends = bends;
    sa.bestState.curIntersections = intersections;
    sa.bestState.curPowerPenalty = power;
    sa.bestState.gridW = bestW;
    sa.bestState.gridH = bestH;
    sa.bestState.energy = energy;
    sa.bestGridWidth = bestW;
    sa.bestGridHeight = bestH;

    const bool valid = (overlap == 0 && oob == 0 && unrouted == 0 && power == 0);
    sa.bestStateIsStale = !valid;
    return valid;
}

void ensureBestValidState(CompactorSA& sa,
                          FixedOutlineGrid& grid,
                          const std::vector<LogicNet>& nets,
                          bool enableDynamicPorts) {
    if (sa.bestState.nodes.empty()) {
        return;
    }
    
    // Only reconcile if routing is missing
    // DON'T reconcile stale states - routing is non-deterministic and we'd lose the original solution
    // Stale states should be preserved as-is (they represent best effort from previous runs)
    if (sa.bestState.routing.empty()) {
        // Routing is missing - need to recalculate it
        reconcileBestValidState(sa, grid, nets, enableDynamicPorts);
    }
    // If bestState has routing (even if stale), leave it alone!
}

BlueprintParser::OptimizerStateMetadata makeOptimizerStateMetadata(const CompactorSA& sa) {
    BlueprintParser::OptimizerStateMetadata meta;
    meta.hasState = true;
    meta.currentState = makeStatsFromState(sa.currentState);
    meta.currentRouting = sa.currentState.routing;
    
    // Check if bestState is perfectly valid (all penalties zero)
    const bool bestLooksValid =
        !sa.bestState.nodes.empty() &&
        !sa.bestStateIsStale &&
        sa.bestState.curOverlap == 0 &&
        sa.bestState.curOOB == 0 &&
        sa.bestState.curUnrouted == 0 &&
        sa.bestState.curPowerPenalty == 0;
    
    // Always save bestState if it has nodes (preserves loaded states across runs)
    // Mark as "valid" only if it meets all constraints
    if (!sa.bestState.nodes.empty()) {
        meta.hasBestValidState = true;  // Has a best state (not necessarily perfect)
        meta.bestValidState = makeStatsFromState(sa.bestState);
        meta.bestValidNodes = sa.bestState.nodes;
        meta.bestValidRouting = sa.bestState.routing;
        meta.bestValidGridWidth = sa.bestGridWidth;
        meta.bestValidGridHeight = sa.bestGridHeight;
        meta.bestValidStateIsStale = !bestLooksValid || sa.bestStateIsStale;
    } else {
        meta.hasBestValidState = false;
    }
    
    meta.iteration = sa.iterationCount.load();
    meta.temperature = sa.temperature;
    meta.isRunning = sa.isRunning;
    return meta;
}

bool applyBestState(CompactorSA& sa,
                   FixedOutlineGrid& grid,
                   std::vector<FacilityNode>& nodes,
                   const std::vector<LogicNet>& nets,
                   bool recalculateRouting,
                   bool enableDynamicPorts) {
    // Check if bestState exists AND is valid
    if (!sa.hasBestState()) {
        return false;
    }
    
    // CRITICAL: Also check if bestState is actually valid (not just non-empty)
    const bool bestIsValid = sa.bestState.curOverlap == 0 && 
                             sa.bestState.curOOB == 0 && 
                             sa.bestState.curUnrouted == 0 && 
                             sa.bestState.curPowerPenalty == 0;
    
    if (!bestIsValid) {
        DEBUG_LOG("ApplyBest", "REJECTED: bestState is INVALID | "
                  << "Overlap=" << sa.bestState.curOverlap
                  << " OOB=" << sa.bestState.curOOB
                  << " Unrouted=" << sa.bestState.curUnrouted
                  << " Power=" << sa.bestState.curPowerPenalty);
        return false;
    }
    
    DEBUG_LOG("ApplyBest", "BEFORE: grid=" << grid.width << "x" << grid.height 
              << " | bestGrid=" << sa.bestGridWidth << "x" << sa.bestGridHeight
              << " | nodes[0]=(" << (nodes.empty() ? -1 : nodes[0].x) << "," << (nodes.empty() ? -1 : nodes[0].y) << ")"
              << " | bestState.nodes[0]=(" << (sa.bestState.nodes.empty() ? -1 : sa.bestState.nodes[0].x) 
              << "," << (sa.bestState.nodes.empty() ? -1 : sa.bestState.nodes[0].y) << ")");
    
    // Copy bestState nodes to external display vector
    nodes = sa.bestState.nodes;
    
    // Copy bestState to currentState (THIS FIXES THE GUI BUG)
    // The GUI was updating nodes but not currentState, so getLatestNodes() returned stale positions
    sa.currentState = sa.bestState;
    
    // Restore grid dimensions from when bestState was saved
    if (sa.bestGridWidth > 0 && sa.bestGridHeight > 0) {
        grid.width = sa.bestGridWidth;
        grid.height = sa.bestGridHeight;
    }
    
    // Update state metrics based on routing strategy
    if (recalculateRouting) {
        // GUI path: Recalculate routing for immediate visual feedback
        auto routedNets = Router::routeAll(nodes, nets, grid.width, grid.height,
                                          sa.config.zeta, sa.config.eta, enableDynamicPorts);
        sa.syncState(nodes, routedNets);
    } else {
        // CLI path: Just refresh metrics, routing happens later
        sa.refreshState();
    }
    
    DEBUG_LOG("ApplyBest", "AFTER: grid=" << grid.width << "x" << grid.height 
              << " | nodes[0]=(" << (nodes.empty() ? -1 : nodes[0].x) << "," << (nodes.empty() ? -1 : nodes[0].y) << ")"
              << " | currentState.nodes[0]=(" << (sa.currentState.nodes.empty() ? -1 : sa.currentState.nodes[0].x)
              << "," << (sa.currentState.nodes.empty() ? -1 : sa.currentState.nodes[0].y) << ")");
    
    return true;
}

bool restoreBestStateFromMetadata(CompactorSA& sa,
                                  const BlueprintParser::OptimizerStateMetadata& savedState) {
    // Check if saved metadata has valid bestState
    if (!savedState.hasBestValidState || savedState.bestValidNodes.empty()) {
        return false;
    }
    
    // Restore all bestState fields from metadata
    sa.bestState.nodes = savedState.bestValidNodes;
    sa.bestState.routing = savedState.bestValidRouting;
    sa.bestState.energy = savedState.bestValidState.energy;
    sa.bestState.curWireLen = savedState.bestValidState.wireLength;
    sa.bestState.curOverlap = savedState.bestValidState.overlap;
    sa.bestState.curOOB = savedState.bestValidState.outOfBounds;
    sa.bestState.curUnrouted = savedState.bestValidState.unrouted;
    sa.bestState.curBends = savedState.bestValidState.bends;
    sa.bestState.curIntersections = savedState.bestValidState.intersections;
    sa.bestState.curPowerPenalty = savedState.bestValidState.powerPenalty;
    sa.bestState.gridW = savedState.bestValidState.gridWidth;
    sa.bestState.gridH = savedState.bestValidState.gridHeight;
    
    // Restore grid dimensions
    sa.bestGridWidth = savedState.bestValidGridWidth;
    sa.bestGridHeight = savedState.bestValidGridHeight;
    
    // Restore stale flag
    sa.bestStateIsStale = savedState.bestValidStateIsStale;
    
    return true;
}

bool tryUpdateBestState(CompactorSA& sa, const CompactorSA::LayoutState& candidate) {
    // Shared best state update logic for both ST-SA and MT-SA
    // Only update if candidate is valid and BETTER than current bestState
    
    const bool candidateIsValid = (candidate.curOverlap == 0 && candidate.curOOB == 0 && 
                                   candidate.curUnrouted == 0 && candidate.curPowerPenalty == 0);
    
    if (!candidateIsValid) {
        return false; // Candidate is invalid, don't update
    }
    
    // Candidate is valid - now check if it's better than bestState
    const bool bestIsValid = (sa.bestState.curOverlap == 0 && sa.bestState.curOOB == 0 && 
                              sa.bestState.curUnrouted == 0 && sa.bestState.curPowerPenalty == 0);
    
    // If no valid bestState yet, accept this candidate
    if (!bestIsValid || sa.bestState.nodes.empty()) {
        sa.bestState.copyFrom(candidate);
        sa.bestGridWidth = sa.grid ? sa.grid->width : -1;
        sa.bestGridHeight = sa.grid ? sa.grid->height : -1;
        sa.bestStateIsStale = false;
        
        DEBUG_LOG("BestState", "NEW BEST STATE (first valid) | Energy: " << candidate.energy 
                  << " | Grid: " << sa.bestGridWidth << "x" << sa.bestGridHeight);
        return true;
    }
    
    // Both are valid - compare with GRID SIZE PRIORITY
    // For valid states: smaller grid is ALWAYS better (compactness priority)
    // Only use energy as tiebreaker when grid sizes are equal
    
    const int candidateGridSize = (sa.grid ? sa.grid->width * sa.grid->height : candidate.gridW * candidate.gridH);
    const int bestGridSize = (sa.bestGridWidth > 0 ? sa.bestGridWidth * sa.bestGridHeight : sa.bestState.gridW * sa.bestState.gridH);
    
    bool shouldUpdate = false;
    const char* reason = "";
    
    if (candidateGridSize < bestGridSize) {
        // Smaller grid - ALWAYS better for valid states
        shouldUpdate = true;
        reason = "smaller grid";
    } else if (candidateGridSize == bestGridSize) {
        // Same grid size - use energy as tiebreaker
        if (candidate.energy < sa.bestState.energy) {
            shouldUpdate = true;
            reason = "same grid, lower energy";
        }
    }
    // else: candidateGridSize > bestGridSize - NEVER update (larger grid is worse)
    
    if (shouldUpdate) {
        sa.bestState.copyFrom(candidate);
        sa.bestGridWidth = sa.grid ? sa.grid->width : -1;
        sa.bestGridHeight = sa.grid ? sa.grid->height : -1;
        sa.bestStateIsStale = false;
        
        DEBUG_LOG("BestState", "NEW BEST STATE (" << reason << ") | Energy: " << candidate.energy 
                  << " | Grid: " << sa.bestGridWidth << "x" << sa.bestGridHeight
                  << " | Old grid: " << (bestGridSize > 0 ? std::to_string(bestGridSize) : "N/A"));
        return true;
    }
    
    return false;
}

} // namespace OptimizerHelpers
