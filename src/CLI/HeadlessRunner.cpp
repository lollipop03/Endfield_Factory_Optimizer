#include "HeadlessRunner.h"
#include "Core/BlueprintParser.h"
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
    sa.init(nodes, nets, grid);
    
    // Initial routing
    std::vector<RoutedNet> routedNets = Router::routeAll(nodes, nets, grid.width, grid.height, 
                                                          config.zeta, config.eta, config.enableDynamicPorts);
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
        // Restore bestState BEFORE MT-SA so it can be preserved
        if (savedBestState.hasBestValidState && !savedBestState.bestValidNodes.empty()) {
            std::cout << "Restoring best valid state from saved layout...\n";
            sa.bestState.nodes = savedBestState.bestValidNodes;
            sa.bestState.energy = savedBestState.bestValidState.energy;
            sa.bestState.curWireLen = savedBestState.bestValidState.wireLength;
            sa.bestState.curOverlap = savedBestState.bestValidState.overlap;
            sa.bestState.curOOB = savedBestState.bestValidState.outOfBounds;
            sa.bestState.curUnrouted = savedBestState.bestValidState.unrouted;
            sa.bestState.curBends = savedBestState.bestValidState.bends;
            sa.bestState.curIntersections = savedBestState.bestValidState.intersections;
            sa.bestState.curPowerPenalty = savedBestState.bestValidState.powerPenalty;
            sa.bestState.gridW = savedBestState.bestValidState.gridWidth;
            sa.bestState.gridH = savedBestState.bestValidState.gridHeight;
            sa.bestGridWidth = savedBestState.bestValidGridWidth;
            sa.bestGridHeight = savedBestState.bestValidGridHeight;
            sa.bestStateIsStale = savedBestState.bestValidStateIsStale;
            std::cout << "  Restored best state: energy=" << sa.bestState.energy 
                      << ", nodes=" << sa.bestState.nodes.size()
                      << ", grid=" << sa.bestGridWidth << "x" << sa.bestGridHeight << "\n";
        }
        
        std::cout << "Using MT-SA with " << args.threads << " threads\n";
        CompactorMT mt;
        mt.runParallel(sa, args.threads, args.iterations);
        
        // Get final state after MT-SA completion
        sa.getLatestNodes(nodes);
    } else {
        // Single-SA mode
        sa.start(); // This clears bestState, so we restore after
        
        // Restore bestState AFTER sa.start() (which clears it)
        if (savedBestState.hasBestValidState && !savedBestState.bestValidNodes.empty()) {
            std::cout << "Restoring best valid state from saved layout...\n";
            sa.bestState.nodes = savedBestState.bestValidNodes;
            sa.bestState.energy = savedBestState.bestValidState.energy;
            sa.bestState.curWireLen = savedBestState.bestValidState.wireLength;
            sa.bestState.curOverlap = savedBestState.bestValidState.overlap;
            sa.bestState.curOOB = savedBestState.bestValidState.outOfBounds;
            sa.bestState.curUnrouted = savedBestState.bestValidState.unrouted;
            sa.bestState.curBends = savedBestState.bestValidState.bends;
            sa.bestState.curIntersections = savedBestState.bestValidState.intersections;
            sa.bestState.curPowerPenalty = savedBestState.bestValidState.powerPenalty;
            sa.bestState.gridW = savedBestState.bestValidState.gridWidth;
            sa.bestState.gridH = savedBestState.bestValidState.gridHeight;
            sa.bestGridWidth = savedBestState.bestValidGridWidth;
            sa.bestGridHeight = savedBestState.bestValidGridHeight;
            sa.bestStateIsStale = savedBestState.bestValidStateIsStale;
            std::cout << "  Restored best state: energy=" << sa.bestState.energy 
                      << ", nodes=" << sa.bestState.nodes.size()
                      << ", grid=" << sa.bestGridWidth << "x" << sa.bestGridHeight << "\n";
        }
        
        int lastReport = 0;
        int reportInterval = args.iterations / 20; // Report 20 times during run
        if (reportInterval < 1000) reportInterval = 1000;
        
        // Run optimization loop
        while (sa.isRunning && sa.iterationCount < args.iterations) {
            sa.runBatch(1000);
            sa.getLatestNodes(nodes);
            
            // Update routing
            routedNets = Router::routeAll(nodes, nets, grid.width, grid.height, 
                                          config.zeta, config.eta, config.enableDynamicPorts);
            sa.syncState(nodes, routedNets);
            
            // Auto-shrink if enabled
            if (args.autoShrink) {
                const float overlap = sa.calcOverlapArea();
                const float oob = grid.calcOutOfBoundsPenalty(nodes);
                
                if (overlap == 0 && oob == 0 && sa.currentState.curUnrouted == 0 && sa.currentState.curPowerPenalty == 0) {
                    if (grid.width > 5 && grid.height > 5) {
                        const int iter = sa.iterationCount.load();
                        if ((iter / 200) % 2 == 0) grid.width--;
                        else grid.height--;
                        sa.refreshState();
                        
                        if (sa.currentState.curOverlap == 0 && sa.currentState.curOOB == 0 && 
                            sa.currentState.curUnrouted == 0 && sa.currentState.curPowerPenalty == 0) {
                            sa.bestState = sa.currentState;
                            sa.bestGridWidth = grid.width;
                            sa.bestGridHeight = grid.height;
                            sa.bestStateIsStale = false;
                        }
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
    
    // Get final nodes from SA (ensures we have bestState if it was restored)
    sa.getLatestNodes(nodes);
    
    std::cout << "\nOptimization complete!\n";
    std::cout << "Total iterations: " << sa.iterationCount << "\n";
    std::cout << "Final energy: " << sa.currentState.energy << "\n";
    std::cout << "Final grid: " << grid.width << "x" << grid.height << "\n";
    
    // Apply best state if available
    if (sa.hasBestState()) {
        nodes = sa.bestState.nodes;
        if (sa.bestGridWidth > 0 && sa.bestGridHeight > 0) {
            grid.width = sa.bestGridWidth;
            grid.height = sa.bestGridHeight;
        }
        std::cout << "Applied best valid state (energy: " << sa.bestState.energy << ")\n";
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
    routedNets = Router::routeAll(nodes, nets, grid.width, grid.height,
                                  config.zeta, config.eta, config.enableDynamicPorts);
    sa.syncState(nodes, routedNets);

    // Ensure best-valid state metadata is up to date at save time
    // Only reconcile if we modified bestState during this run
    const bool currentValid =
        (sa.currentState.curOverlap == 0 && sa.currentState.curOOB == 0 &&
         sa.currentState.curUnrouted == 0 && sa.currentState.curPowerPenalty == 0);
    bool bestStateWasModified = false;
    if (currentValid && (!sa.hasBestState() || sa.currentState.energy < sa.bestState.energy || sa.bestStateIsStale)) {
        sa.bestState = sa.currentState;
        sa.bestGridWidth = grid.width;
        sa.bestGridHeight = grid.height;
        sa.bestStateIsStale = false;
        bestStateWasModified = true;
    }
    // Only reconcile metrics if we created/updated bestState in this run
    // (Otherwise preserve exact loaded metrics to avoid routing non-determinism)
    if (bestStateWasModified) {
        OptimizerHelpers::ensureBestValidState(sa, grid, nets, config.enableDynamicPorts);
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
    std::cout << "  Grid dimensions: " << grid.width << "x" << grid.height << "\n";
    
    // Save result
    std::cout << "\nSaving result to " << args.outputFile << "...\n";
    BlueprintParser::Layout outLayout;
    outLayout.nodes = std::move(nodes);
    outLayout.nets = std::move(nets);
    outLayout.optimizerState = OptimizerHelpers::makeOptimizerStateMetadata(sa);
    
    if (!BlueprintParser::saveLayout(outLayout, args.outputFile)) {
        std::cerr << "Error: Failed to save output file: " << args.outputFile << "\n";
        return 1;
    }
    
    std::cout << "Done!\n";
    return 0;
}

} // namespace Headless
