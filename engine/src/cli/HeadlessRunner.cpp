/**
 * @file HeadlessRunner.cpp
 * @brief Headless (CLI) optimization mode implementation using shared OptimizerSession
 */

#include "cli/HeadlessRunner.h"
#include "core/Debug.h"
#include "optimizer/StateHelpers.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <thread>

namespace Headless {

int run(const CLI::Arguments& args) {
    OptimizerHelpers::OptimizerSession session;
    session.autoShrink = args.autoShrink;
    session.enableLP = args.enableLP;
    session.autoManagePylons = args.autoManagePylons;
    session.maxIterations = args.iterations;
    session.randomSeed = args.seed;
    session.budgetMs = args.budgetMs;

    CompactorSA::SAConfig config;
    config.initialTemp = args.initialTemp;
    config.coolingRate = args.coolingRate;
    config.enableDynamicPorts = args.enableDynamicPorts;
    if (args.portExitGuardMode == "reject") config.portExitGuardMode = CompactorSA::PortExitGuardMode::Reject;
    else if (args.portExitGuardMode == "retry") config.portExitGuardMode = CompactorSA::PortExitGuardMode::Retry;
    else config.portExitGuardMode = CompactorSA::PortExitGuardMode::Off;
    config.enableExitAwareProposals = args.enableExitAwareProposals;
    session.sa.config = config;
    session.sa.temperature = config.initialTemp;

    std::cout << "=== Endfield Factory Optimizer - Headless Mode ===\n";
    std::cout << "Input:  " << args.inputFile << "\n";
    std::cout << "Output: " << args.outputFile << "\n";
    std::cout << "Grid:   " << args.gridWidth << "x" << args.gridHeight
              << ((args.gridWidthSpecified || args.gridHeightSpecified) ? " (override)" : " (default / from JSON)") << "\n";
    if (args.iterations > 0) {
        std::cout << "Iterations: " << args.iterations << " (max)\n";
    } else if (args.threads > 0) {
        std::cout << "Iterations: cool to " << config.minTemperature
                  << " (MT-SA cap: " << OptimizerHelpers::Defaults::DEFAULT_MT_MAX_ITERATIONS << ")\n";
    } else {
        std::cout << "Iterations: cool to " << config.minTemperature << "\n";
    }
    std::cout << "Temperature: " << config.initialTemp << " (cooling: " << config.coolingRate << ")\n";
    std::cout << "Threads: " << (args.threads > 0 ? std::to_string(args.threads) + " (MT-SA)" : "1 (ST-SA)") << "\n";
    if (args.seed >= 0) std::cout << "Seed: " << args.seed << "\n";
    if (args.budgetMs > 0) std::cout << "Budget: " << args.budgetMs << " ms\n";
    std::cout << "Auto-shrink: " << (session.autoShrink ? "enabled" : "disabled") << "\n";
    std::cout << "LP compaction: " << (session.enableLP ? "enabled" : "disabled") << "\n";
    std::cout << "Dynamic ports: " << (config.enableDynamicPorts ? "enabled" : "disabled") << "\n";
    std::cout << "Port exit guard: " << args.portExitGuardMode << "\n";
    if (config.enableExitAwareProposals) std::cout << "Exit-aware proposals: enabled\n";
    std::cout << "Auto-manage pylons: " << (session.autoManagePylons ? "enabled" : "disabled") << "\n";
    std::cout << "\nLoading layout...\n";

    // Set default grid before loading (saved layout grid takes precedence unless overridden)
    session.grid = FixedOutlineGrid(args.gridWidth, args.gridHeight);

    const int widthOverride = args.gridWidthSpecified ? args.gridWidth : -1;
    const int heightOverride = args.gridHeightSpecified ? args.gridHeight : -1;
    const std::array<bool, 4>* waterSidesOverride = args.waterSidesSpecified ? &args.waterSides : nullptr;
    if (!session.loadLayout(args.inputFile, widthOverride, heightOverride,
                            args.northIO, args.westIO, args.regionOverride, waterSidesOverride)) {
        std::cerr << "Error: Failed to load input file: " << args.inputFile << "\n";
        return 1;
    }

    std::cout << "Loaded " << session.nodes.size() << " nodes and " << session.nets.size() << " nets"
              << " (grid: " << session.grid.width << "x" << session.grid.height
              << ", region: " << regionModeToString(session.ioLineConfig.region) << ")\n";

    if (session.sa.hasBestValidState()) {
        std::cout << "Restored best valid state from saved layout: energy=" << session.sa.bestValidState.energy
                  << ", nodes=" << session.sa.bestValidState.nodes.size()
                  << ", grid=" << session.sa.bestValidState.gridW << "x" << session.sa.bestValidState.gridH << "\n";
    }

    std::cout << "\nStarting optimization...\n";
    std::cout << "Initial energy: " << session.sa.currentState.energy << "\n";
    std::cout << "  Overlap: " << session.sa.currentState.curOverlap << "\n";
    std::cout << "  Out of bounds: " << session.sa.currentState.curOOB << "\n";
    std::cout << "  Unrouted nets: " << session.sa.currentState.curUnrouted << "\n";
    std::cout << "  Unpowered penalty: " << session.sa.currentState.curPowerPenalty << "\n";
    std::cout << "  IO Line penalty: " << session.sa.currentState.curIOLinePenalty << "\n\n";

    // Estimate expected iterations for progress reporting when running until cooled
    int expectedIterations = args.iterations;
    if (expectedIterations <= 0) {
        const double coolingSteps = std::log(static_cast<double>(config.minTemperature) / config.initialTemp)
                                  / std::log(static_cast<double>(config.coolingRate));
        expectedIterations = std::max(1000, static_cast<int>(std::ceil(coolingSteps)));
        if (args.threads > 0) {
            expectedIterations = std::min(expectedIterations, OptimizerHelpers::Defaults::DEFAULT_MT_MAX_ITERATIONS);
        }
    }
    int reportInterval = std::max(1000, expectedIterations / 20);
    int lastReport = 0;

    auto reportProgress = [&]() {
        const int iter = session.sa.iterationCount.load();
        if (iter - lastReport >= reportInterval) {
            lastReport = iter;
            const auto snap = session.sa.getStatsSnapshot();
            const int pct = std::min(100, static_cast<int>(static_cast<double>(iter) / expectedIterations * 100.0));
            std::cout << "Progress: " << pct << "% "
                      << "| Iter: " << iter
                      << " | Temp: " << snap.temperature
                      << " | Energy: " << snap.energy
                      << " | Grid: " << snap.gridW << "x" << snap.gridH
                      << "\n";
        }
    };

    const auto tSaStart = std::chrono::steady_clock::now();
    if (args.threads > 0) {
        std::cout << "Using MT-SA with " << args.threads << " threads\n";
        session.startParallel(config, args.threads, args.iterations);
        while (session.isOptimizing()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
            session.stepOptimization(0, /*syncDisplayState=*/false);
            reportProgress();
        }
    } else {
        session.startSingleThread(config);
        while (session.isOptimizing()) {
            session.stepOptimization(OptimizerHelpers::Defaults::STEPS_PER_FRAME, /*syncDisplayState=*/false);
            reportProgress();
        }
    }

    const auto tFinStart = std::chrono::steady_clock::now();
    const OptimizerHelpers::FinishSummary summary = session.finishOptimization();
    const auto tFinEnd = std::chrono::steady_clock::now();

    std::cout << "\nOptimization complete!\n";
    std::cout << "Total iterations: " << session.sa.iterationCount.load() << "\n";
    if (summary.appliedBestValid) {
        std::cout << "Applied best valid state (energy: " << session.sa.bestValidState.energy << ")\n";
    } else {
        std::cout << "  Note: No best valid state available (using best state found)\n";
    }
    if (summary.lpApplied) {
        std::cout << "LP compaction applied. Grid: " << session.grid.width << "x" << session.grid.height;
        if (summary.lpAreaSaved > 0 || summary.lpLinesFolded > 0) {
            std::cout << " (saved " << summary.lpAreaSaved << " cells, folded " << summary.lpLinesFolded << " lines)";
        }
        std::cout << "\n";
    } else if (summary.lpReverted) {
        std::cout << "LP compaction reverted (invalidated layout).\n";
    } else if (summary.lpSkippedInvalid) {
        std::cout << "Skipping LP compaction (layout not valid)\n";
    }
    if (summary.pylonsAdded > 0 || summary.pylonsRemoved > 0) {
        std::cout << "Auto-pylon adjustment: +" << summary.pylonsAdded
                  << " added, -" << summary.pylonsRemoved << " removed\n";
    }

    // Build exact export artifact first so the strict export gate verifies what would actually be written
    // (buildExportLayout refreshes routes, commits dynamic ports, and syncs optimizer metadata).
    const auto tExpStart = std::chrono::steady_clock::now();
    const BlueprintParser::Layout exportLayout = session.buildExportLayout();
    const auto tExpEnd = std::chrono::steady_clock::now();
    const auto saMs = std::chrono::duration_cast<std::chrono::milliseconds>(tFinStart - tSaStart).count();
    const auto finalizeMs = std::chrono::duration_cast<std::chrono::milliseconds>(tFinEnd - tFinStart).count();
    const auto exportMs = std::chrono::duration_cast<std::chrono::milliseconds>(tExpEnd - tExpStart).count();
    std::cout << "  Phase timing: SA=" << saMs << "ms, Finalize=" << finalizeMs << "ms, Export=" << exportMs << "ms\n";
    const auto& st = session.sa.currentState;
    if (args.strict) {
        const auto ver = Router::verifyRouting(session.nodes, session.nets, session.routedNets,
                                               session.grid.width, session.grid.height,
                                               session.sa.config.enableDynamicPorts);
        const bool stateOk = st.validateState(session.sa);
        if (!st.isValid() || !ver.valid || !stateOk) {
            std::cerr << "Error: exported layout violates hard constraints; not saving "
                      << args.outputFile << " (pass --allow-invalid to save anyway)\n";
            std::cerr << "  Overlap: " << st.curOverlap << "\n";
            std::cerr << "  Out of bounds: " << st.curOOB << "\n";
            std::cerr << "  Unrouted nets: " << st.curUnrouted << " / " << session.nets.size() << "\n";
            std::cerr << "  Unpowered penalty: " << st.curPowerPenalty << "\n";
            std::cerr << "  IO Line penalty: " << st.curIOLinePenalty << "\n";
            if (!ver.valid) {
                std::cerr << "  verifyRouting failed: " << ver.error << "\n";
            }
            if (!stateOk) {
                std::cerr << "  validateState failed\n";
            }
            return 2;
        }
    }

    // Save exact verified artifact without re-mutating session state.
    std::cout << "\nSaving result to " << args.outputFile << "...\n";
    if (!BlueprintParser::saveLayout(exportLayout, args.outputFile)) {
        std::cerr << "Error: Failed to save output file: " << args.outputFile << "\n";
        return 1;
    }

    // Final statistics (matching GUI Stats panel)
    std::cout << "\nFinal Statistics:\n";
    if (config.portExitGuardMode != CompactorSA::PortExitGuardMode::Off) {
        std::cout << "  Port exit guard rejections: " << session.sa.portExitGuardRejections()
                  << " (retries: " << session.sa.portExitGuardRetriesUsed() << ")\n";
    }
    std::cout << "  Status: " << (st.isValid() ? "SUCCESS" : "FAIL") << "\n";
    std::cout << "  Energy: " << st.energy << "\n";
    if (!session.sa.bestState.nodes.empty()) {
        std::cout << "  Best Energy: " << session.sa.bestState.energy << "\n";
    }
    std::cout << "  Wire Length: " << st.curWireLen << "\n";
    std::cout << "  Overlap: " << st.curOverlap << "\n";
    std::cout << "  Out of bounds: " << st.curOOB << "\n";
    std::cout << "  Unrouted nets: " << st.curUnrouted << " / " << session.nets.size() << "\n";
    std::cout << "  Bends: " << st.curBends << "\n";
    std::cout << "  Unpowered penalty: " << st.curPowerPenalty << "\n";
    std::cout << "  IO Line penalty: " << st.curIOLinePenalty << "\n";
    std::cout << "  Grid dimensions: " << session.grid.width << "x" << session.grid.height << "\n";
    const auto frontier = session.sa.getParetoFrontier();
    if (!frontier.empty()) {
        std::cout << "  Pareto frontier: " << frontier.size() << " point(s) [";
        for (size_t i = 0; i < frontier.size(); ++i) {
            if (i > 0) std::cout << ", ";
            const auto& p = frontier[i];
            std::cout << p.gridW << "x" << p.gridH << "=" << p.area
                      << "/len=" << p.routedLength << "/bends=" << p.bends;
        }
        std::cout << "]\n";
    }

    std::cout << "\nDone!\n";
    return 0;
}

} // namespace Headless
