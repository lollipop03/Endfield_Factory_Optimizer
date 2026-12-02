/**
 * @file CompactorLPInternal.h
 * @brief Internal corridor/port types and 1D compaction declarations shared across CompactorLP translation units.
 */
#pragma once

#include "optimizer/CompactorLP.h"
#include "optimizer/ConstraintGeometry.h"
#include <cstdint>
#include <vector>

namespace CompactorLPDetail {

constexpr uint8_t kBeltHorz = 1u << 0;
constexpr uint8_t kBeltVert = 1u << 1;
constexpr uint8_t kBeltTurn = 1u << 2;
constexpr uint8_t kPipeHorz = 1u << 3;
constexpr uint8_t kPipeVert = 1u << 4;
constexpr uint8_t kPipeTurn = 1u << 5;

struct ActivePortExit {
    int nodeIdx = -1;
    int dxOff = 0; ///< Exit cell X relative to node.x
    int dyOff = 0; ///< Exit cell Y relative to node.y
};

inline bool areAllRoutesValid(const std::vector<RoutedNet>& routes, size_t netCount) {
    if (routes.size() != netCount) return false;
    for (const auto& r : routes) {
        if (!r.success) return false;
    }
    return true;
}

std::vector<uint8_t> buildCorridorGrid(const std::vector<RoutedNet>& routes, int gridW, int gridH);

std::vector<ActivePortExit> extractActivePortExits(const std::vector<FacilityNode>& nodes,
                                                   const std::vector<LogicNet>& nets,
                                                   const std::vector<RoutedNet>* routes);

void redockExteriorPumps(std::vector<FacilityNode>& nodes,
                         int oldW, int oldH,
                         int newW, int newH,
                         const IOLineConfig* ioCfg);

bool compact1D(std::vector<FacilityNode>& nodes,
               const std::vector<ActivePortExit>& activeExits,
               const std::vector<RoutedNet>* routes,
               const IOLineConfig* ioCfg,
               int gridW,
               int gridH,
               bool isXAxis,
               bool reserveCorridors,
               bool reservePortKeepouts);

} // namespace CompactorLPDetail
