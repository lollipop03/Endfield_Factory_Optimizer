/**
 * @file HeadlessRunner.cpp
 * @brief Headless (CLI) optimization mode implementation
 */

#include "HeadlessRunner.h"
#include "Core/BlueprintParser.h"
#include "Core/Debug.h"
#include "Core/LogicNet.h"
#include "Optimizer/FixedOutlineGrid.h"
#include "Optimizer/CompactorSA.h"
#include "Optimizer/CompactorMT.h"
#include "Optimizer/CompactorLP.h"
#include "Optimizer/Router.h"
#include "Optimizer/StateHelpers.h"
#include <iostream>
#include <algorithm>

namespace Headless {

int run(const CLI::Arguments& args) {
    // Enable debug output if compiled with DEBUG_OUTPUT
    Debug::setOutputEnabled(true);
    
    std::cout << "=== Endfield Factory Optimizer - Headless Mode ===\n";
    std::cout << "Input:  " << args.inputFile << "\n";
    std::cout << "Output: " << args.outputFile << "\n";
    std::cout << "Grid:   " << args.gridWidth << "x" << args.gridHeight << "\n";
    std::cout << "Iterations: " << args.iterations << "\n";
    std::cout << "Temperature: " << args.initialTemp << " (cooling: " << args.coolingRate << ")\n";
    std::cout << "Threads: " << (args.threads > 0 ? std::to_string(args.threads) + " (MT-SA)" : "1 (single-SA)") << "\n";
    std::cout << "Auto-shrink: " << (args.autoShrink ? "enabled" : "disabled") << "\n";
    std::cout << "LP compaction: " << (args.enableLP ? "enabled" : "disabled") << "\n";
    std::cout << "\nLoading layout...\n";
    
    // Load input layout
    BlueprintParser::Layout layout;
    if (!BlueprintParser::loadLayout(layout, args.inputFile)) {
        std::cerr << "Error: Failed to load input file: " << args.inputFile << "\n";
        return 1;
    }
    
    std::vector<FacilityNode> nodes = std::move(layout.nodes);
    std::vector<LogicNet> nets = std::move(layout.nets);

    // Apply CLI overrides to IO Lines
    if (args.ioOverride == 0) layout.ioLines.enabled = false;
    else if (args.ioOverride == 1) layout.ioLines.enabled = true;
    
    if (args.northIO >= 0) {
        layout.ioLines.lengths[IOLineConfig::DIR_N] = args.northIO;
        layout.ioLines.enabled = true; 
    }
    if (args.westIO >= 0) {
        layout.ioLines.lengths[IOLineConfig::DIR_W] = args.westIO;
        layout.ioLines.enabled = true;
    }
    
    std::cout << "Loaded " << nodes.size() << " nodes and " << nets.size() << " nets\n";
    
    // Initialize grid and optimizer
    FixedOutlineGrid grid(args.gridWidth, args.gridHeight);
    CompactorSA sa;
    
    // Configure SA
    CompactorSA::SAConfig config;
    config.initialTemp = args.initialTemp;
    config.coolingRate = args.coolingRate;
    sa.config = config;
    sa.temperature = config.initialTemp;
    
    // Initialize optimizer
    sa.init(nodes, nets, grid, &layout.ioLines);
    
    // Initial routing
    std::vector<RoutedNet> routedNets = Router::routeAll(nodes, nets, grid.width, grid.height, 
                                                          config.zeta, config.enableDynamicPorts);
    sa.syncState(nodes, routedNets);
    
    // Save loaded bestState for restoration after sa.start()
    BlueprintParser::OptimizerStateMetadata savedBestState = layout.optimizerState;
    
    std::cout << "\nStarting optimization...\n";
    std::cout << "Initial energy: " << sa.currentState.energy << "\n";
    std::cout << "  Overlap: " << sa.currentState.curOverlap << "\n";
    std::cout << "  Out of bounds: " << sa.currentState.curOOB << "\n";
    std::cout << "  Unrouted nets: " << sa.currentState.curUnrouted << "\n";
    std::cout << "\n";
    
    // Choose optimization method based on threads argument
    if (args.threads > 0) {
        // MT-SA mode - does NOT call sa.start() because mt.runParallel handles initialization
        // CLI-specific: Restore bestState BEFORE MT-SA so it can be preserved
        if (OptimizerHelpers::restoreBestStateFromMetadata(sa, savedBestState)) {
            std::cout << "Restoring best valid state from saved layout...\n";
            std::cout << "  Restored best valid state: energy=" << sa.bestValidState.energy 
                      << ", nodes=" << sa.bestValidState.nodes.size()
                      << ", grid=" << sa.bestValidState.gridW << "x" << sa.bestValidState.gridH << "\n";
            
            sa.currentState = sa.bestValidState;
        }
        
        std::cout << "Using MT-SA with " << args.threads << " threads\n";
        CompactorMT mt;
        mt.runParallel(sa, args.threads, args.iterations);
        
        // No need to getLatestNodes here - applyBestState will extract from bestState
    } else {
        // Single-SA mode
        sa.start(); // This clears bestState, so we restore after
        
        // CLI-specific: Restore bestState AFTER sa.start() (which clears it)
        if (OptimizerHelpers::restoreBestStateFromMetadata(sa, savedBestState)) {
            std::cout << "Restoring best valid state from saved layout...\n";
            std::cout << "  Restored best valid state: energy=" << sa.bestValidState.energy 
                      << ", nodes=" << sa.bestValidState.nodes.size()
                      << ", grid=" << sa.bestValidState.gridW << "x" << sa.bestValidState.gridH << "\n";
        }
        
        int lastReport = 0;
        int reportInterval = args.iterations / 20; // Report 20 times during run
        if (reportInterval < 1000) reportInterval = 1000;
        
        // Run optimization loop
        while (sa.isRunning && sa.iterationCount < args.iterations) {
            sa.runBatch(1000);
            // No need to getLatestNodes or re-route here - perturbRandom already computed routing
            // and stored it in currentState. We only extract nodes for final display/save.
            
            // Auto-shrink if enabled
            if (args.autoShrink && sa.currentState.isValid()) {
                if (grid.width > 5 && grid.height > 5) {
                    const int iter = sa.iterationCount.load();
                    if ((iter / 200) % 2 == 0) grid.width--;
                    else grid.height--;
                    sa.refreshState();
                    
                    if (sa.currentState.isValid()) {
                        sa.bestValidState = sa.currentState;
                        if (sa.bestState.nodes.empty() || sa.currentState.energy < sa.bestState.energy) sa.bestState = sa.currentState;
                    }
                }
            }
            
            // Progress reporting
            if (sa.iterationCount - lastReport >= reportInterval) {
                lastReport = sa.iterationCount;
                const float progress = static_cast<float>(sa.iterationCount) / args.iterations * 100.0f;
                std::cout << "Progress: " << static_cast<int>(progress) << "% "
                          << "| Iter: " << sa.iterationCount 
                          << " | Temp: " << sa.temperature
                          << " | Energy: " << sa.currentState.energy
                          << " | Grid: " << grid.width << "x" << grid.height
                          << "\n";
            }
        }
        
        sa.stop();
    }
    
    // No need to getLatestNodes here - applyBestState will extract from bestState
    
    std::cout << "\nOptimization complete!\n";
    std::cout << "Total iterations: " << sa.iterationCount << "\n";
    std::cout << "Final energy: " << sa.currentState.energy << "\n";
    std::cout << "Final grid: " << grid.width << "x" << grid.height << "\n";
    
    // CLI-specific: Call core logic helper to apply bestValidState
    if (OptimizerHelpers::applyBestValidState(sa, grid, nodes, nets, false, config.enableDynamicPorts)) {
        std::cout << "Applied best valid state (energy: " << sa.bestValidState.energy << ")\n";
    } else {
        std::cout << "  Note: No best valid state available\n";
    }
    
    // LP compaction if enabled and valid
    if (args.enableLP) {
        const float overlap = sa.calcOverlapArea();
        const float oob = grid.calcOutOfBoundsPenalty(nodes);
        
        if (overlap == 0 && oob == 0) {
            std::cout << "\nApplying LP compaction...\n";
            CompactorLP::compact(nodes, nets);
            
            // Update grid dimensions
            int maxX = 0, maxY = 0;
            for (const auto& n : nodes) {
                maxX = std::max(maxX, n.x + n.getW());
                maxY = std::max(maxY, n.y + n.getH());
            }
            if (maxX > 0) grid.width = maxX;
            if (maxY > 0) grid.height = maxY;
            
            std::cout << "LP compaction complete. Final grid: " << grid.width << "x" << grid.height << "\n";
        } else {
            std::cout << "\nSkipping LP compaction (layout not valid)\n";
        }
    }

    // Final routing + exact state sync for output stats/metadata correction
    if (sa.hasBestValidState() && !sa.bestValidState.routing.empty()) {
        DEBUG_LOG("CLI", "Using preserved routing from bestValidState (" << sa.bestValidState.routing.size() << " nets)");
        routedNets = sa.bestValidState.routing;
        nodes = sa.bestValidState.nodes;
        grid.width = sa.bestValidState.gridW > 0 ? sa.bestValidState.gridW : grid.width;
        grid.height = sa.bestValidState.gridH > 0 ? sa.bestValidState.gridH : grid.height;
    } else {
        DEBUG_LOG("CLI", "Recalculating routing)");
        routedNets = Router::routeAll(nodes, nets, grid.width, grid.height,
                                      config.zeta, config.enableDynamicPorts);
    }
    sa.syncState(nodes, routedNets);

    // Keep bestState updated with currentState if it's the absolute best 
    // (applyBestValidState makes currentState=bestValidState, but what if a non-valid state is bestState?)
    if (sa.bestState.nodes.empty() || sa.currentState.energy < sa.bestState.energy) {
        sa.bestState = sa.currentState;
    }
    
    // Final statistics
    std::cout << "\nFinal Statistics:\n";
    std::cout << "  Overlap: " << sa.calcOverlapArea() << "\n";
    std::cout << "  Out of bounds: " << grid.calcOutOfBoundsPenalty(nodes) << "\n";
    int unrouted = 0;
    for (const auto& rn : routedNets) {
        if (!rn.success) unrouted++;
    }
    std::cout << "  Unrouted nets: " << unrouted << " / " << nets.size() << "\n";
    if (layout.ioLines.enabled) {
        std::cout << "  IO Line penalty: " << sa.calcIOLinePenalty() << "\n";
    }
    std::cout << "  Grid dimensions: " << grid.width << "x" << grid.height << "\n";
    
    // Save result
    std::cout << "\nSaving result to " << args.outputFile << "...\n";
    BlueprintParser::Layout outLayout;
    outLayout.nodes = std::move(nodes);
    outLayout.nets = std::move(nets);
    outLayout.ioLines = layout.ioLines;
    outLayout.optimizerState = OptimizerHelpers::makeOptimizerStateMetadata(sa);
    
    if (!BlueprintParser::saveLayout(outLayout, args.outputFile)) {
        std::cerr << "Error: Failed to save output file: " << args.outputFile << "\n";
        return 1;
    }
    
    std::cout << "Done!\n";
    return 0;
}

} // namespace Headless
