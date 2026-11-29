/**
 * @file IOLineConfig.h
 * @brief Regional IO configuration for Valley IV perimeter lines and Wolong (Wuling) constraints.
 */
#pragma once
#include "core/GameData.h"
#include <array>

/**
 * @brief Configuration for regional IO and Wolong factory constraints.
 *
 * - Valley IV (`RegionMode::ValleyIV`): stretchable perimeter Depot Bus lines along
 *   North (`DIR_N`) and West (`DIR_W`). Wolong-exclusive and fluid facilities are blocked.
 * - Wolong (`RegionMode::Wolong`): Valley IV perimeter lines are disabled; Depot Loaders/
 *   Unloaders attach to Depot Bus Ports (`4x4`) and transitively connected Depot Bus Sections
 *   (`4x8`), external fluid/gas extractors dock outside enabled `waterSides` (N/E/S/W),
 *   and Underground Conduits pair 1-to-1 within `UDPIPE_MAX_DISTANCE` (300 cells).
 */
struct IOLineConfig {
    static constexpr int DIR_NW = 0;
    static constexpr int DIR_N  = 1;
    static constexpr int DIR_NE = 2;
    static constexpr int DIR_W  = 3;
    static constexpr int DIR_C  = 4;
    static constexpr int DIR_E  = 5;
    static constexpr int DIR_SW = 6;
    static constexpr int DIR_S  = 7;
    static constexpr int DIR_SE = 8;

    static constexpr int WATER_N = 0;
    static constexpr int WATER_E = 1;
    static constexpr int WATER_S = 2;
    static constexpr int WATER_W = 3;

    /// Active regional ruleset (defaults to Valley IV for backward compatibility).
    RegionMode region = RegionMode::ValleyIV;

    /// Backward-compatible field; runtime forces this true.
    bool enabled = true;

    /// Valley IV perimeter IO line lengths (0-80 cells; DIR_N and DIR_W functional).
    std::array<int, 9> lengths = {0, 0, 0, 0, 0, 0, 0, 0, 0};

    /// Wolong external water/fluid entry edges (N, E, S, W outside the grid boundary).
    std::array<bool, 4> waterSides = {false, false, false, false};

    /// Wolong Core AIC Depot Bus caps (0 = unlimited; defaults match verified in-game caps).
    int maxBusPorts = 1;
    int maxBusSections = 12;

    [[nodiscard]] bool isWolong() const noexcept { return region == RegionMode::Wolong; }
    [[nodiscard]] int northLength() const noexcept { return lengths[DIR_N]; }
    [[nodiscard]] int westLength()  const noexcept { return lengths[DIR_W]; }
    [[nodiscard]] bool hasWaterSide(int side) const noexcept {
        return side >= 0 && side < 4 && waterSides[static_cast<size_t>(side)];
    }
    [[nodiscard]] bool hasAnyWaterSide() const noexcept {
        return waterSides[0] || waterSides[1] || waterSides[2] || waterSides[3];
    }
};
