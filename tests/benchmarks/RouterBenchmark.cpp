/**
 * @file RouterBenchmark.cpp
 * @brief Native microbenchmark comparing PortSearchMode, RouterWorkspace,
 *        IncrementalRoutingState, and NetOrderingMode on realistic Endfield layouts.
 */

#include "core/FacilityNode.h"
#include "core/GameData.h"
#include "core/IOLineConfig.h"
#include "core/LogicNet.h"
#include "optimizer/CompactorSA.h"
#include "optimizer/FixedOutlineGrid.h"
#include "optimizer/Router.h"

#include <chrono>
#include <iomanip>
#include <iostream>
#include <random>
#include <string>
#include <vector>

namespace {

FacilityNode makeNode(int id, const std::string& typeId, int x, int y, int rotation = 0) {
    FacilityNode n;
    n.id = id;
    n.typeId = typeId;
    n.x = x;
    n.y = y;
    n.rotation = rotation;
    if (const auto* ft = GameData::instance().getFacilityType(typeId)) {
        n.baseW = ft->gridW;
        n.baseH = ft->gridH;
    }
    return n;
}

struct BenchLayout {
    std::vector<FacilityNode> nodes;
    std::vector<LogicNet> nets;
    int gridW = 28;
    int gridH = 22;
};

BenchLayout buildDenseMultiNetLayout() {
    BenchLayout b;
    b.gridW = 28;
    b.gridH = 22;
    b.nodes = {
        makeNode(0, "ITEM_PORT_WINDER_1", 1, 1, 0),       // 6x4 (6 out)
        makeNode(1, "ITEM_PORT_FURNANCE_1", 10, 1, 0),    // 3x3
        makeNode(2, "ITEM_PORT_GRINDER_1", 16, 1, 0),     // 3x3
        makeNode(3, "ITEM_PORT_SHAPER_1", 22, 1, 0),      // 3x3
        makeNode(4, "ITEM_PORT_MIX_POOL_1", 9, 8, 0),     // 5x5 (belt + pipe)
        makeNode(5, "ITEM_PORT_PUMP_1", 1, 9, 270),       // 3x3 (pipe out)
        makeNode(6, "ITEM_PORT_LIQUID_CLEANER_1", 18, 9, 270),
        makeNode(7, "ITEM_PORT_SP_HUB_1", 17, 13, 0),     // 9x9 (14 in)
        makeNode(8, "ITEM_PORT_GRINDER_1", 1, 15, 270),
        makeNode(9, PYLON_ID, 7, 6, 0),
        makeNode(10, XIRANITE_PYLON_ID, 15, 6, 0),
    };
    b.nets = {
        {0, 1, "item_a", -1, -1, TransportKind::Conveyor},
        {0, 4, "item_b", -1, -1, TransportKind::Conveyor},
        {0, 8, "item_c", -1, -1, TransportKind::Conveyor},
        {1, 2, "item_d", -1, -1, TransportKind::Conveyor},
        {2, 3, "item_e", -1, -1, TransportKind::Conveyor},
        {3, 7, "item_f", -1, -1, TransportKind::Conveyor},
        {4, 7, "item_g", -1, -1, TransportKind::Conveyor},
        {8, 7, "item_h", -1, -1, TransportKind::Conveyor},
        {5, 4, "ITEM_LIQUID_WATER", -1, -1, TransportKind::Pipe},
        {4, 6, "ITEM_LIQUID_SEWAGE", -1, -1, TransportKind::Pipe},
    };
    return b;
}

void benchPortSearchModes(const BenchLayout& layout) {
    std::cout << "\n=== 1. PortSearchMode & Workspace Benchmark (10-net dual-layer layout, 200 reps) ===\n";
    constexpr int kReps = 200;

    auto runMode = [&](const char* label, PortSearchMode mode, bool reuseWorkspace) {
        RouterOptions opts;
        opts.bendWeight = 10.0f;
        opts.enableDynamicPorts = true;
        opts.portSearchMode = mode;
        opts.maxPairwiseAttempts = 12;

        RouterWorkspace ws;
        uint64_t totalExpanded = 0;
        int lastOk = 0, lastBends = 0;

        const auto t0 = std::chrono::steady_clock::now();
        for (int r = 0; r < kReps; ++r) {
            auto routes = Router::routeAll(layout.nodes, layout.nets, layout.gridW, layout.gridH,
                                           opts, nullptr, reuseWorkspace ? &ws : nullptr);
            if (reuseWorkspace) totalExpanded += ws.lastExpandedNodes;
            if (r == kReps - 1) {
                lastOk = 0;
                lastBends = 0;
                for (const auto& rt : routes) {
                    if (rt.success) {
                        ++lastOk;
                        lastBends += rt.bends;
                    }
                }
            }
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double avgUs = std::chrono::duration<double, std::micro>(t1 - t0).count() / kReps;
        std::cout << std::left << std::setw(34) << label
                  << " | avg=" << std::fixed << std::setprecision(1) << std::setw(7) << avgUs << " us"
                  << " | ok=" << lastOk << "/" << layout.nets.size()
                  << " | bends=" << std::setw(3) << lastBends
                  << " | avgExpanded=" << (reuseWorkspace ? (totalExpanded / kReps) : 0) << "\n";
        if (mode == PortSearchMode::MultiSourceTarget && lastOk != static_cast<int>(layout.nets.size())) {
            std::cerr << "ERROR: MultiSourceTarget failed to route all nets in microbenchmark\n";
            std::exit(1);
        }
    };

    runMode("PairwiseBounded(12) [no ws]", PortSearchMode::PairwiseBounded, false);
    runMode("PairwiseBounded(12) [reused ws]", PortSearchMode::PairwiseBounded, true);
    runMode("PairwiseAdaptiveExpand [reused ws]", PortSearchMode::PairwiseAdaptiveExpand, true);
    runMode("MultiSourceTarget [reused ws]", PortSearchMode::MultiSourceTarget, true);
}

void benchFullVsIncrementalSA(const BenchLayout& base) {
    std::cout << "\n=== 2. Full routeAll vs IncrementalRoutingState (2000 late-SA moves, 90% reject) ===\n";
    constexpr int kSteps = 2000;

    auto runLoop = [&](bool useIncremental, int& outUnroutedSum) {
        auto nodes = base.nodes;
        RouterOptions opts;
        opts.bendWeight = 10.0f;
        opts.enableDynamicPorts = true;
        opts.portSearchMode = PortSearchMode::MultiSourceTarget;

        RouterWorkspace ws;
        IncrementalRoutingState inc;
        if (useIncremental) {
            inc.rebuildFull(nodes, base.nets, base.gridW, base.gridH, opts, ws);
        }

        std::mt19937 rng(12345);
        std::uniform_int_distribution<int> nodeDist(0, static_cast<int>(nodes.size()) - 1);
        std::uniform_int_distribution<int> stepDelta(-2, 2);

        const auto t0 = std::chrono::steady_clock::now();
        int totalUnroutedSum = 0;
        for (int step = 0; step < kSteps; ++step) {
            const int idx = nodeDist(rng);
            FacilityNode oldN = nodes[idx];
            nodes[idx].x = std::clamp(nodes[idx].x + stepDelta(rng), 0, std::max(0, base.gridW - nodes[idx].getW()));
            nodes[idx].y = std::clamp(nodes[idx].y + stepDelta(rng), 0, std::max(0, base.gridH - nodes[idx].getH()));
            nodes[idx].invalidatePortCache();

            const bool accept = (step % 10 == 0); // Simulate 90% reject rate of late SA
            if (useIncremental) {
                int ci[1] = {idx};
                auto res = inc.evaluateMove(nodes, base.nets, ci, &oldN, 1, false, ws);
                totalUnroutedSum += res.unrouted;
                if (accept) {
                    inc.commitPendingMove();
                } else {
                    nodes[idx] = oldN;
                    inc.rollbackPendingMove(nodes, base.nets);
                }
            } else {
                auto routes = Router::routeAll(nodes, base.nets, base.gridW, base.gridH, opts, nullptr, &ws);
                for (const auto& r : routes) if (!r.success) ++totalUnroutedSum;
                if (!accept) {
                    nodes[idx] = oldN;
                }
            }
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        const double itersPerSec = (kSteps * 1000.0) / std::max(0.001, ms);
        std::cout << std::left << std::setw(34)
                  << (useIncremental ? "IncrementalRoutingState" : "Full routeAll [reused ws]")
                  << " | time=" << std::fixed << std::setprecision(1) << std::setw(7) << ms << " ms"
                  << " | iters/s=" << std::setprecision(0) << std::setw(7) << itersPerSec;
        if (useIncremental) {
            std::cout << " | avgAffected=" << std::setprecision(2)
                      << (static_cast<double>(inc.totalAffectedNetsRerouted()) / kSteps)
                      << "/" << base.nets.size();
        }
        std::cout << " | unroutedSum=" << totalUnroutedSum << "\n";
        outUnroutedSum = totalUnroutedSum;
        return ms;
    };

    int fullUnroutedSum = 0;
    int incUnroutedSum = 0;
    const double fullMs = runLoop(false, fullUnroutedSum);
    const double incMs = runLoop(true, incUnroutedSum);
    const double speedup = fullMs / std::max(0.001, incMs);
    std::cout << "Incremental speedup over full routeAll: " << std::fixed << std::setprecision(2)
              << speedup << "x\n";
    if (incUnroutedSum > fullUnroutedSum + 20) {
        std::cerr << "ERROR: IncrementalRouter unroutedSum regression ("
                  << incUnroutedSum << " > " << fullUnroutedSum << ")\n";
        std::exit(1);
    }
    if (speedup < 1.25) {
        std::cerr << "ERROR: IncrementalRouter speedup regression (" << speedup << "x < 1.25x)\n";
        std::exit(1);
    }
}

void benchNetOrderingModes() {
    std::cout << "\n=== 3. NetOrderingMode Comparison (50 randomized dense layouts) ===\n";
    auto base = buildDenseMultiNetLayout();

    auto runOrdering = [&](const char* label, NetOrderingMode mode) {
        RouterOptions opts;
        opts.bendWeight = 10.0f;
        opts.enableDynamicPorts = true;
        opts.portSearchMode = PortSearchMode::MultiSourceTarget;
        opts.netOrderingMode = mode;
        opts.maxFailFirstRetries = 1;

        RouterWorkspace ws;
        std::mt19937 rng(999);
        std::uniform_int_distribution<int> dxDist(-1, 1);
        std::uniform_int_distribution<int> dyDist(-1, 1);

        int totalRouted = 0;
        int totalNets = 0;
        int totalBends = 0;
        const auto t0 = std::chrono::steady_clock::now();

        for (int trial = 0; trial < 50; ++trial) {
            auto nodes = base.nodes;
            for (auto& n : nodes) {
                n.x = std::clamp(n.x + dxDist(rng), 0, std::max(0, base.gridW - n.getW()));
                n.y = std::clamp(n.y + dyDist(rng), 0, std::max(0, base.gridH - n.getH()));
                n.invalidatePortCache();
            }
            auto routes = Router::routeAll(nodes, base.nets, base.gridW, base.gridH, opts, nullptr, &ws);
            for (const auto& r : routes) {
                ++totalNets;
                if (r.success) {
                    ++totalRouted;
                    totalBends += r.bends;
                }
            }
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double avgUs = std::chrono::duration<double, std::micro>(t1 - t0).count() / 50.0;
        std::cout << std::left << std::setw(24) << label
                  << " | avg=" << std::fixed << std::setprecision(1) << std::setw(7) << avgUs << " us"
                  << " | routed=" << totalRouted << "/" << totalNets
                  << " | totalBends=" << totalBends << "\n";
    };

    runOrdering("ShortestFirst", NetOrderingMode::ShortestFirst);
    runOrdering("ConstrainedFirst", NetOrderingMode::ConstrainedFirst);
    runOrdering("AdaptiveFailFirst(1)", NetOrderingMode::AdaptiveFailFirst);
}

} // namespace

int main() {
    const auto& gd = GameData::instance();
    if (gd.getFacilityTypes().empty()) {
        std::cerr << "ERROR: GameData not loaded (run from repository root)\n";
        return 1;
    }

    const auto layout = buildDenseMultiNetLayout();
    benchPortSearchModes(layout);
    benchFullVsIncrementalSA(layout);
    benchNetOrderingModes();
    return 0;
}
