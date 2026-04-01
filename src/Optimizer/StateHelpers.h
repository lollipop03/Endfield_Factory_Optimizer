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

} // namespace OptimizerHelpers
