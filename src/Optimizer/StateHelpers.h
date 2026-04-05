/** @file StateHelpers.h - Utility functions for optimizer state management and validation. */
#pragma once

#include "CompactorSA.h"
#include "FixedOutlineGrid.h"
#include "Core/BlueprintParser.h"
#include "Core/LogicNet.h"
#include <vector>

/**
 * @namespace OptimizerHelpers
 * @brief Helper functions for managing and validating optimizer states shared by CLI and GUI
 */
namespace OptimizerHelpers {

/**
 * @brief Converts a CompactorSA layout state into serializable statistics
 * @param state The SA layout state containing nodes and metrics
 * @return Layout statistics structure for export
 */
[[nodiscard]] BlueprintParser::LayoutStats makeStatsFromState(const CompactorSA::LayoutState& state);

/**
 * @brief Calculates total overlap area between all facility nodes
 * @param nodes Vector of facility nodes to check for overlaps
 * @return Total overlapping area in grid cells
 */
[[nodiscard]] int calcOverlapAreaForNodes(const std::vector<FacilityNode>& nodes);

/**
 * @brief Attempts to reconcile and update the best valid state in the optimizer
 * @param sa Simulated annealing optimizer instance
 * @param grid Grid bounds for out-of-bounds checking
 * @param nets Logic nets for routing validation
 * @param enableDynamicPorts Whether dynamic port selection is enabled
 * @return true if a valid state was found and set, false otherwise
 */
bool reconcileBestValidState(CompactorSA& sa,
                             FixedOutlineGrid& grid,
                             const std::vector<LogicNet>& nets,
                             bool enableDynamicPorts);

/**
 * @brief Ensures the optimizer has a valid best state, using current state if necessary
 * @param sa Simulated annealing optimizer instance
 * @param grid Grid bounds for validation
 * @param nets Logic nets for routing
 * @param enableDynamicPorts Whether dynamic port selection is enabled
 */
void ensureBestValidState(CompactorSA& sa,
                          FixedOutlineGrid& grid,
                          const std::vector<LogicNet>& nets,
                          bool enableDynamicPorts);

/**
 * @brief Creates optimizer state metadata for serialization to layout files
 * @param sa Simulated annealing optimizer instance
 * @return Metadata structure containing SA configuration and best state info
 */
[[nodiscard]] BlueprintParser::OptimizerStateMetadata makeOptimizerStateMetadata(const CompactorSA& sa);

/**
 * @brief Apply bestState to current state, restoring nodes, grid, and metrics
 * @details CORE LOGIC: Pure state transformation with no UI/console output.
 *          Used by both GUI (Apply button) and CLI (after optimization).
 *          Copies bestState to currentState and external nodes, ensuring full synchronization.
 * @param sa Simulated annealing optimizer instance
 * @param grid Grid bounds to update with bestState dimensions
 * @param nodes External node vector to update with bestState positions
 * @param nets Logic nets for routing recalculation (if enabled)
 * @param recalculateRouting If true, re-routes nets and syncs state; if false, just refreshes metrics
 * @param enableDynamicPorts Whether dynamic port selection is enabled for routing
 * @return true if bestState was successfully applied, false if no bestState exists
 */
bool applyBestState(CompactorSA& sa,
                   FixedOutlineGrid& grid,
                   std::vector<FacilityNode>& nodes,
                   const std::vector<LogicNet>& nets,
                   bool recalculateRouting,
                   bool enableDynamicPorts);

/**
 * @brief Restore bestState from saved metadata (e.g., from loaded JSON)
 * @details CORE LOGIC: Pure state restoration with no UI/console output.
 *          Used by CLI when loading saved layouts.
 *          Maps all fields from serialized metadata to SA's internal bestState.
 * @param sa Simulated annealing optimizer instance
 * @param savedState Metadata loaded from layout file
 * @return true if bestState was successfully restored, false if savedState is invalid
 */
bool restoreBestStateFromMetadata(CompactorSA& sa,
                                  const BlueprintParser::OptimizerStateMetadata& savedState);

/**
 * @brief Attempts to update bestState with a candidate state if it's better and valid
 * @details SHARED LOGIC: Used by both ST-SA (perturbRandom) and MT-SA (syncPush).
 *          Only updates bestState if candidate is:
 *          1. Valid (overlap=0, OOB=0, unrouted=0, power=0)
 *          2. Better energy than current bestState
 * @param sa Simulated annealing optimizer instance
 * @param candidate Candidate state to potentially promote to bestState
 * @return true if bestState was updated, false otherwise
 */
bool tryUpdateBestState(CompactorSA& sa, const CompactorSA::LayoutState& candidate);

/**
 * @brief Verifies routing for a state with estimated routing metrics
 * @details Runs actual A* routing if state has routingIsEstimated=true and claims 0 unrouted.
 *          Used to validate states loaded from files that may have stale/estimated routing.
 * @param[in] sa Optimizer instance
 * @param[in] candidate State to verify
 * @param[out] outUnrouted Verified unrouted count (or candidate's if not estimated)
 * @param[out] outBends Verified bend count
 * @param[out] outIntersections Verified intersection count
 * @param[out] outEnergy Verified energy
 * @param[out] outRouting Verified routing (empty if routing wasn't estimated)
 * @return true if routing was verified (state had estimated routing), false otherwise
 */
bool verifyRoutingIfEstimated(const CompactorSA& sa, 
                              const CompactorSA::LayoutState& candidate,
                              int& outUnrouted,
                              int& outBends,
                              int& outIntersections,
                              int64_t& outEnergy,
                              std::vector<RoutedNet>& outRouting);

} // namespace OptimizerHelpers
