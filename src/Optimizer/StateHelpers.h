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
 * @brief Attempts a single safe auto-shrink step on the grid.
 * @details Shrinks width or height by 1, validates the new state, and rolls back if invalid.
 *          Preference alternates by iteration to avoid biasing one axis.
 * @param sa Simulated annealing optimizer instance
 * @param grid Grid bounds to shrink
 * @param minGridSize Minimum allowed width/height (inclusive)
 * @param alternationPeriod Iteration period used to alternate preferred shrink axis
 * @return true if a shrink step was applied and kept, false otherwise
 */
bool tryAutoShrinkStep(CompactorSA& sa,
                       FixedOutlineGrid& grid,
                       int minGridSize = 5,
                       int alternationPeriod = 200);



/**
 * @brief Creates optimizer state metadata for serialization to layout files
 * @param sa Simulated annealing optimizer instance
 * @return Metadata structure containing SA configuration and best state info
 */
[[nodiscard]] BlueprintParser::OptimizerStateMetadata makeOptimizerStateMetadata(const CompactorSA& sa);

/**
 * @brief Apply bestValidState to current state, restoring nodes, grid, and metrics
 * @details CORE LOGIC: Pure state transformation with no UI/console output.
 *          Used by both GUI (Apply button) and CLI (after optimization).
 *          Copies bestValidState to currentState and external nodes, ensuring full synchronization.
 * @param sa Simulated annealing optimizer instance
 * @param grid Grid bounds to update with bestValidState dimensions
 * @param nodes External node vector to update with bestValidState positions
 * @param nets Logic nets for routing recalculation (if enabled)
 * @param recalculateRouting If true, re-routes nets and syncs state; if false, just refreshes metrics
 * @param enableDynamicPorts Whether dynamic port selection is enabled for routing
 * @return true if bestValidState was successfully applied, false if no bestValidState exists
 */
bool applyBestValidState(CompactorSA& sa,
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



} // namespace OptimizerHelpers
