/**
 * @file PylonManager.h
 * @brief Stage-boundary automatic Electric/Xiranite Pylon starvation repair and compaction pruning.
 */
#pragma once

#include "core/FacilityNode.h"
#include "core/IOLineConfig.h"
#include "core/LogicNet.h"
#include "optimizer/FixedOutlineGrid.h"
#include "optimizer/Router.h"
#include <string>
#include <vector>

namespace PylonManager {

/**
 * @brief Selects the appropriate legal pylon facility type ID for the active region and layout.
 *
 * Valley IV always uses Electric Pylon (`PYLON_ID`). Wolong preserves the existing pylon type
 * if present (preferring Xiranite Pylon when mixed) and defaults to `XIRANITE_PYLON_ID`.
 */
[[nodiscard]] std::string selectPylonType(const std::vector<FacilityNode>& nodes,
                                          const IOLineConfig* ioCfg);

/**
 * @brief Pre-SA starvation bootstrap.
 *
 * Adds minimal unpinned pylons before SA starts when powered facilities are guaranteed to be
 * power-starved (0 existing pylons, pinned powered facilities requiring more pylons than exist,
 * or powered footprint area exceeding conservative single-pylon capacity).
 *
 * @return Number of pylons added.
 */
int bootstrapForStarvation(std::vector<FacilityNode>& nodes,
                           const FixedOutlineGrid& grid,
                           const IOLineConfig* ioCfg);

/**
 * @brief Post-SA starvation repair.
 *
 * Greedily places minimal unpinned 2x2 pylons in legal free cells (expanding the grid only if
 * completely packed and allowed by pinned exterior pumps) until all powered facilities are covered
 * or no further legal progress is possible.
 *
 * @return Number of pylons added.
 */
int repairStarvation(std::vector<FacilityNode>& nodes,
                     const std::vector<LogicNet>& nets,
                     FixedOutlineGrid& grid,
                     const IOLineConfig* ioCfg,
                     const RouterOptions& routerOpts,
                     std::vector<RoutedNet>* routedNets = nullptr,
                     bool allowGridExpand = true);

/**
 * @brief Post-SA / Post-LP excess pylon pruning and set-cover consolidation.
 *
 * Never moves or deletes pinned pylons. First removes in-place redundant unpinned pylons,
 * then (when >= 2 unpinned pylons remain) attempts a greedy 2x2 set-cover consolidation into
 * strictly fewer pylons while preserving full validity and routing.
 *
 * @return Number of pylons removed.
 */
int pruneExcessPylons(std::vector<FacilityNode>& nodes,
                      const std::vector<LogicNet>& nets,
                      const FixedOutlineGrid& grid,
                      const IOLineConfig* ioCfg,
                      const RouterOptions& routerOpts,
                      std::vector<RoutedNet>* routedNets = nullptr);

} // namespace PylonManager
