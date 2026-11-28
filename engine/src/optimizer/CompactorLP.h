#pragma once

#include "core/FacilityNode.h"
#include "core/IOLineConfig.h"
#include "core/LogicNet.h"
#include "optimizer/Router.h"
#include <cstdint>
#include <vector>

/**
 * @brief Multi-constraint difference-constraint LP layout compactor.
 *
 * Encodes AABB non-overlap, belt corridors, active port-exit keep-outs,
 * Electric Pylon coverage, Valley IV perimeter IO lines, and Wolong Depot Bus
 * coupling as 1D mixed difference constraints solved via SPFA longest-path,
 * paired with bounded routing-aware empty-line folding for final compaction.
 */
class CompactorLP {
public:
    enum class Mode {
        FastInProgress, ///< Single fast Stage 1 pass (0 router calls if unchanged, <=1 if moved).
        FullFinal       ///< Multi-stage LP (Corridor, Relaxed, Dynamic-Port) + bounded empty-line folding.
    };

    struct Options {
        const std::vector<RoutedNet>* initialRoutes = nullptr;
        const IOLineConfig* ioLineConfig = nullptr;
        int gridW = 0;
        int gridH = 0;
        int minGridSize = 5;
        bool allowShrinkGrid = true;
        float bendWeight = 10.0f;
        bool enableDynamicPorts = true;
        int alpha = 1;
        int zeta = 10;
        bool startWithX = true;
        Mode mode = Mode::FullFinal;
    };

    struct Result {
        bool moved = false;
        bool improved = false;
        bool valid = false;
        int gridW = 0;
        int gridH = 0;
        int64_t energy = 0;
        int lpPassesRun = 0;
        int linesFolded = 0;
        int routerCalls = 0;
        std::vector<RoutedNet> routes;
    };

    /** @brief Context-aware LP compaction with monotone feasibility guarantee. */
    static Result compact(std::vector<FacilityNode>& nodes,
                          const std::vector<LogicNet>& nets,
                          const Options& options);

    /** @brief Backward-compatible overload using default FullFinal options. */
    static void compact(std::vector<FacilityNode>& nodes, const std::vector<LogicNet>& nets);
};
