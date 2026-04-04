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
        // CLI-specific: Restore bestState BEFORE MT-SA so it can be preserved
        if (OptimizerHelpers::restoreBestStateFromMetadata(sa, savedBestState)) {
            // CLI-specific: Report restoration success
            std::cout << "Restoring best valid state from saved layout...\n";
            std::cout << "  Restored best state: energy=" << sa.bestState.energy 
                      << ", nodes=" << sa.bestState.nodes.size()
                      << ", grid=" << sa.bestGridWidth << "x" << sa.bestGridHeight << "\n";
            
            // CRITICAL: Copy bestState to currentState so MT-SA workers start from the restored solution
            // Workers copy from currentState (CompactorMT line 46), not bestState
            // If we don't do this, workers start with the wrong node positions and routing
            sa.currentState = sa.bestState;
            
            // CLI-specific: Validation warnings
            if (savedBestState.bestValidStateIsStale) {
                std::cout << "  Note: Restored state marked as stale (may need revalidation)\n";
            }
        }
        
        std::cout << "Using MT-SA with " << args.threads << " threads\n";
        CompactorMT mt;
        mt.runParallel(sa, args.threads, args.iterations);
        
        // Get final state after MT-SA completion
        sa.getLatestNodes(nodes);
    } else {
        // Single-SA mode
        sa.start(); // This clears bestState, so we restore after
        
        // CLI-specific: Restore bestState AFTER sa.start() (which clears it)
        if (OptimizerHelpers::restoreBestStateFromMetadata(sa, savedBestState)) {
            // CLI-specific: Report restoration success
            std::cout << "Restoring best valid state from saved layout...\n";
            std::cout << "  Restored best state: energy=" << sa.bestState.energy 
                      << ", nodes=" << sa.bestState.nodes.size()
                      << ", grid=" << sa.bestGridWidth << "x" << sa.bestGridHeight << "\n";
            
            // CLI-specific: Validation warnings
            if (savedBestState.bestValidStateIsStale) {
                std::cout << "  Note: Restored state marked as stale (may need revalidation)\n";
            }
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
    
    // CLI-specific: Call core logic helper to apply bestState
    if (OptimizerHelpers::applyBestState(sa, grid, nodes, nets, false, config.enableDynamicPorts)) {
        // CLI-specific: Report what happened
        std::cout << "Applied best valid state (energy: " << sa.bestState.energy << ")\n";
        
        // CLI-specific: Validation warnings
        if (sa.bestState.curUnrouted > 0) {
            std::cout << "  Note: Best state has " << sa.bestState.curUnrouted << " unrouted nets\n";
        }
    } else {
        std::cout << "  Note: No best state available\n";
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
    // IMPORTANT: Only recalculate if bestState doesn't have routing (to avoid A* non-determinism)
    if (sa.hasBestState() && !sa.bestState.routing.empty()) {
        // Use saved routing from bestState (avoid recalculation which may differ)
        DEBUG_LOG("CLI", "Using preserved routing from bestState (" << sa.bestState.routing.size() << " nets)");
        routedNets = sa.bestState.routing;
        // Ensure nodes match bestState (should already be true after applyBestState)
        nodes = sa.bestState.nodes;
        grid.width = sa.bestGridWidth > 0 ? sa.bestGridWidth : grid.width;
        grid.height = sa.bestGridHeight > 0 ? sa.bestGridHeight : grid.height;
    } else {
        // No bestState routing - recalculate from current positions
        DEBUG_LOG("CLI", "Recalculating routing (no bestState routing available)");
        routedNets = Router::routeAll(nodes, nets, grid.width, grid.height,
                                      config.zeta, config.eta, config.enableDynamicPorts);
    }
    sa.syncState(nodes, routedNets);

    // Ensure best-valid state metadata is up to date at save time
    // CRITICAL: Never overwrite a valid bestState with an invalid one!
    const bool currentValid =
        (sa.currentState.curOverlap == 0 && sa.currentState.curOOB == 0 &&
         sa.currentState.curUnrouted == 0 && sa.currentState.curPowerPenalty == 0);
    const bool bestIsValid =
        sa.hasBestState() &&
        sa.bestState.curOverlap == 0 && sa.bestState.curOOB == 0 &&
        sa.bestState.curUnrouted == 0 && sa.bestState.curPowerPenalty == 0;
    
    DEBUG_LOG("CLI", "Before final bestState update: currentValid=" << currentValid 
              << ", bestIsValid=" << bestIsValid
              << ", current.energy=" << sa.currentState.energy
              << ", best.energy=" << (sa.hasBestState() ? sa.bestState.energy : -1));
    
    bool bestStateWasModified = false;
    // Only update bestState if:
    // 1. currentState is valid AND
    // 2. EITHER we don't have a valid bestState yet, OR currentState is better
    // NEVER overwrite a valid bestState with invalid currentState!
    if (currentValid && (!bestIsValid || sa.currentState.energy < sa.bestState.energy || sa.bestStateIsStale)) {
        DEBUG_LOG("CLI", "Updating bestState from currentState (energy: " << sa.currentState.energy << ")");
        sa.bestState = sa.currentState;
        sa.bestGridWidth = grid.width;
        sa.bestGridHeight = grid.height;
        sa.bestStateIsStale = false;
        bestStateWasModified = true;
    }
    // Reconcile metrics if we created/updated bestState in this run
    // Or ensure routing is populated if bestState exists but has no routing
    if (bestStateWasModified) {
        OptimizerHelpers::ensureBestValidState(sa, grid, nets, config.enableDynamicPorts);
    } else if (sa.hasBestState() && sa.bestState.routing.empty()) {
        // Restore routing for loaded bestState before saving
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
