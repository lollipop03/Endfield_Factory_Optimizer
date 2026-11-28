/**
 * @file IOLineConfig.h
 * @brief Regional Valley IV perimeter IO line configuration and direction indices.
 */
#pragma once
#include <array>

/**
 * @brief Configuration for IO attachment constraints.
 *
 * For Valley IV, IO lines are stretchable paths along the north and west edges.
 * The same enable flag is also used to activate Wolong bus-attachment checks.
 * The 3x3 direction grid mirrors the Slash Head indicator visible in-game.
 *
 * Index layout (compass rose / numpad order):
 *   7 8 9        NW  N  NE
 *   4 5 6   ->    W  C   E
 *   1 2 3        SW  S  SE
 *
 * Stored as flat array [0..8] = {NW, N, NE, W, C, E, SW, S, SE}.
 * Only indices 1 (North) and 3 (West) are functional for current(Valley IV) region.
 */
struct IOLineConfig {
    static constexpr int DIR_NW = 0;  // future
    static constexpr int DIR_N  = 1;
    static constexpr int DIR_NE = 2;  // future
    static constexpr int DIR_W  = 3;  
    static constexpr int DIR_C  = 4;  // unused
    static constexpr int DIR_E  = 5;  // future
    static constexpr int DIR_SW = 6;  // future
    static constexpr int DIR_S  = 7;  // future
    static constexpr int DIR_SE = 8;  // future

    /// Backward-compatible field; runtime forces this true.
    bool enabled = true;

    /// Length of each IO line (in grid cells, 0 = disabled for that direction)
    /// Valid range: 0–80. Only DIR_N and DIR_W are currently functional.
    std::array<int, 9> lengths = {0, 0, 0, 0, 0, 0, 0, 0, 0};

    /// Convenience accessors
    int northLength() const { return lengths[DIR_N]; }
    int westLength()  const { return lengths[DIR_W]; }
};
