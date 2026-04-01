#include "Core/GameData.h"
#include "Core/BlueprintParser.h"
#include "Core/Debug.h"
#include "Optimizer/FixedOutlineGrid.h"
#include "Optimizer/CompactorSA.h"
#include "Optimizer/CompactorLP.h"
#include "Optimizer/Router.h"
#include "Optimizer/StateHelpers.h"
#include "GUI/AppWindow.h"
#include "GUI/ImGuiLayer.h"
#include "GUI/EventHandlers.h"
#include "CLI/Arguments.h"
#include "Optimizer/CompactorMT.h"

#include "raylib.h"
#include "imgui.h"
#include "rlImGui.h"
#include <thread>
#include <algorithm>
#include <string>
#include <cstring>
#include <iostream>

using namespace OptimizerHelpers;
using namespace GUIHandlers;

// Helper functions are now in separate modules (see Optimizer/StateHelpers.h and GUI/EventHandlers.h)

// Headless optimization function (no GUI)
int runHeadless(const CLI::Arguments& args) {
    std::cout << "=== Endfield Factory Optimizer - Headless Mode ===\n";
    std::cout << "Input:  " << args.inputFile << "\n";
    std::cout << "Output: " << args.outputFile << "\n";
    std::cout << "Grid:   " << args.gridWidth << "x" << args.gridHeight << "\n";
    std::cout << "Iterations: " << args.iterations << "\n";
    std::cout << "Temperature: " << args.initialTemp << " (cooling: " << args.coolingRate << ")\n";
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
    
    std::cout << "\nStarting optimization...\n";
    std::cout << "Initial energy: " << sa.currentState.energy << "\n";
    std::cout << "  Overlap: " << sa.currentState.curOverlap << "\n";
    std::cout << "  Out of bounds: " << sa.currentState.curOOB << "\n";
    std::cout << "  Unrouted nets: " << sa.currentState.curUnrouted << "\n";
    std::cout << "\n";
    
    // Start optimization
    sa.start();
    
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
            float overlap = sa.calcOverlapArea();
            float oob = grid.calcOutOfBoundsPenalty(nodes);
            
            if (overlap == 0 && oob == 0 && sa.currentState.curUnrouted == 0 && sa.currentState.curPowerPenalty == 0) {
                if (grid.width > 5 && grid.height > 5) {
                    int iter = sa.iterationCount.load();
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
            float progress = (float)sa.iterationCount / args.iterations * 100.0f;
            std::cout << "Progress: " << (int)progress << "% "
                      << "| Iter: " << sa.iterationCount 
                      << " | Temp: " << sa.temperature
                      << " | Energy: " << sa.currentState.energy
                      << " | Grid: " << grid.width << "x" << grid.height
                      << "\n";
        }
    }
    
    sa.stop();
    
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
        float overlap = sa.calcOverlapArea();
        float oob = grid.calcOutOfBoundsPenalty(nodes);
        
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

    // Ensure best-valid state metadata is up to date at save time.
    const bool currentValid =
        (sa.currentState.curOverlap == 0 && sa.currentState.curOOB == 0 &&
         sa.currentState.curUnrouted == 0 && sa.currentState.curPowerPenalty == 0);
    if (currentValid && (!sa.hasBestState() || sa.currentState.energy < sa.bestState.energy || sa.bestStateIsStale)) {
        sa.bestState = sa.currentState;
        sa.bestGridWidth = grid.width;
        sa.bestGridHeight = grid.height;
        sa.bestStateIsStale = false;
    }
    ensureBestValidState(sa, grid, nets, config.enableDynamicPorts);
    
    // Final statistics
    std::cout << "\nFinal Statistics:\n";
    std::cout << "  Overlap: " << sa.calcOverlapArea() << "\n";
    std::cout << "  Out of bounds: " << grid.calcOutOfBoundsPenalty(nodes) << "\n";
    int unrouted = 0;
    for (const auto& rn : routedNets) if (!rn.success) unrouted++;
    std::cout << "  Unrouted nets: " << unrouted << " / " << nets.size() << "\n";
    std::cout << "  Grid dimensions: " << grid.width << "x" << grid.height << "\n";
    
    // Save result
    std::cout << "\nSaving result to " << args.outputFile << "...\n";
    BlueprintParser::Layout outLayout;
    outLayout.nodes = nodes;
    outLayout.nets = nets;
    outLayout.optimizerState = makeOptimizerStateMetadata(sa);
    if (!BlueprintParser::saveLayout(outLayout, args.outputFile)) {
        std::cerr << "Error: Failed to save output file: " << args.outputFile << "\n";
        return 1;
    }
    
    std::cout << "Done!\n";
    return 0;
}

int main(int argc, char* argv[]) {
    CLI::Arguments cliArgs = CLI::parseArguments(argc, argv);
    
    // Show help if requested
    if (cliArgs.showHelp) {
        CLI::printHelp();
        return 0;
    }

    if (cliArgs.debugOutput) {
        Debug::setOutputEnabled(true);
    }
    
    // Initialize game data singleton
    GameData::instance();
    
    // Run in headless mode if requested
    if (cliArgs.headless) {
        return runHeadless(cliArgs);
    }

    // === GUI Mode (original code) ===
    
    // Window & Camera
    AppWindow appWindow;
    appWindow.init();
    
    // Grid setup (temporary sizing for camera centering)
    int initialGridW = 30, initialGridH = 30;
    appWindow.camera.target = { ((initialGridW / 2.0f) * AppWindow::CELL_SIZE) / 2.0f, (initialGridH * AppWindow::CELL_SIZE) / 2.0f };

    // Setup ImGui
    rlImGuiSetup(true); // true = dark theme
    ImGui::GetIO().IniFilename = nullptr; // Disable imgui.ini generation

    // State
    std::vector<FacilityNode> nodes;
    std::vector<LogicNet> nets;
    FixedOutlineGrid grid(initialGridW, initialGridH);
    CompactorSA sa;
    CompactorMT mt;
    ImGuiLayer gui;
    std::vector<RoutedNet> routedNets;
    bool routingDirty = true;

    // Start with empty layout
    sa.init(nodes, nets, grid);

    auto markRoutingDirty = [&]() {
        routingDirty = true;
        gui.isStale = true;
    };

    auto updateRoutes = [&](bool force = false) {
        if (!force && !routingDirty) return;
        routedNets = Router::routeAll(nodes, nets, grid.width, grid.height, gui.saConfig.zeta, gui.saConfig.eta, gui.saConfig.enableDynamicPorts);
        sa.syncState(nodes, routedNets);
        routingDirty = false;
    };

    auto refreshOptimizer = [&]() {
        sa.stop();
        mt.stop();
        sa.init(nodes, nets, grid);
        gui.isStale = true;
        routingDirty = true;
        updateRoutes(true);
    };

    auto applyLPAndShrink = [&]() {
        bool lpApplied = false;
        if (gui.enableLP) {
            float overlap = sa.calcOverlapArea();
            float oob = grid.calcOutOfBoundsPenalty(nodes);
            
            if (overlap == 0 && oob == 0) {
            CompactorLP::compact(nodes, nets);
            lpApplied = true;
            
            if (gui.autoShrink) {
                int maxX = 0, maxY = 0;
                for (const auto& n : nodes) {
                    maxX = std::max(maxX, n.x + n.getW());
                    maxY = std::max(maxY, n.y + n.getH());
                }
                if (maxX > 0) grid.width = maxX;
                if (maxY > 0) grid.height = maxY;
            }
            }
        }

        // ALWAYS recalculate routing to match the updated nodes!
        routingDirty = true;
        updateRoutes(true);

        if (lpApplied && sa.currentState.curOverlap == 0 && sa.currentState.curOOB == 0 &&
            sa.currentState.curUnrouted == 0 && sa.currentState.curPowerPenalty == 0) {
            sa.bestState = sa.currentState;
            sa.bestGridWidth = grid.width;
            sa.bestGridHeight = grid.height;
            sa.bestStateIsStale = false;
        }
    };

    // Main loop
    while (!appWindow.shouldClose()) {
        // --- Handle GUI actions ---
        if (gui.requestAddFacility) {
            sa.stop();
            Vector2 worldPos = GetScreenToWorld2D(gui.dropPos, appWindow.camera);
            int gx = (int)round(worldPos.x / AppWindow::CELL_SIZE);
            int gy = (int)round(worldPos.y / AppWindow::CELL_SIZE);
            
            FacilityNode newNode;
            int maxId = -1;
            for (const auto& n : nodes) if (n.id > maxId) maxId = n.id;
            newNode.id = maxId + 1;
            newNode.typeId = gui.dragFacilityId;
            newNode.x = gx;
            newNode.y = gy;
            const auto* ft = GameData::instance().getFacilityType(newNode.typeId);
            if (ft) {
                newNode.baseW = ft->gridW;
                newNode.baseH = ft->gridH;
            }
            nodes.push_back(newNode);
            
            sa.invalidateBestState();
            refreshOptimizer();
        }
        if (gui.requestStart) {
            grid.width = gui.gridWidth;
            grid.height = gui.gridHeight;
            sa.temperature = gui.saConfig.initialTemp;
            sa.config = gui.saConfig;
            sa.start();
        }
        if (gui.requestStop) {
            sa.stop();
            mt.stop();
            
            // Auto-restore grid to bestState if current state is invalid
            if (sa.hasBestState()) {
                bool currentInvalid = (sa.currentState.curOverlap > 0 || 
                                       sa.currentState.curOOB > 0 || 
                                       sa.currentState.curUnrouted > 0 ||
                                       sa.currentState.curPowerPenalty > 0);
                
                bool gridMismatch = (grid.width != sa.bestGridWidth || 
                                     grid.height != sa.bestGridHeight);
                
                if (currentInvalid && gridMismatch) {
                    // Restore grid to bestState dimensions
                    grid.width = sa.bestGridWidth;
                    grid.height = sa.bestGridHeight;
                    gui.gridWidth = grid.width;
                    gui.gridHeight = grid.height;
                    
                    // Restore nodes to bestState
                    nodes = sa.bestState.nodes;
                    sa.currentState = sa.bestState;
                    routingDirty = true;
                    updateRoutes(true);
                    sa.refreshState();
                }
            }
        }
        if (gui.requestReset) {
            sa.reset();
        }
        if (gui.requestApplyBest) {
            // Apply bestState if available
            if (sa.hasBestState()) {
                nodes = sa.bestState.nodes;
                sa.currentState = sa.bestState;
                
                // Restore grid dimensions from when bestState was saved
                if (sa.bestGridWidth > 0 && sa.bestGridHeight > 0) {
                    grid.width = sa.bestGridWidth;
                    grid.height = sa.bestGridHeight;
                    gui.gridWidth = grid.width;
                    gui.gridHeight = grid.height;
                }
                
                // Recalculate routing and refresh state
                routingDirty = true;
                updateRoutes(true);
                sa.refreshState();
                gui.isStale = false;
            }
        }
        if (gui.requestSave) {
            // Force exact route/stat sync before serializing metadata.
            routingDirty = true;
            updateRoutes(true);
            const bool currentValid =
                (sa.currentState.curOverlap == 0 && sa.currentState.curOOB == 0 &&
                 sa.currentState.curUnrouted == 0 && sa.currentState.curPowerPenalty == 0);
            if (currentValid && (!sa.hasBestState() || sa.currentState.energy < sa.bestState.energy || sa.bestStateIsStale)) {
                sa.bestState = sa.currentState;
                sa.bestGridWidth = grid.width;
                sa.bestGridHeight = grid.height;
                sa.bestStateIsStale = false;
            }
            ensureBestValidState(sa, grid, nets, gui.saConfig.enableDynamicPorts);

            BlueprintParser::Layout outLayout;
            outLayout.nodes = nodes;
            outLayout.nets = nets;
            outLayout.optimizerState = makeOptimizerStateMetadata(sa);
            BlueprintParser::saveLayout(outLayout, gui.filename);
        }
        if (gui.requestLoad) {
            BlueprintParser::Layout layout;
            if (BlueprintParser::loadLayout(layout, gui.filename)) {
                sa.stop();
                nodes = std::move(layout.nodes);
                nets = std::move(layout.nets);
                refreshOptimizer();
            }
        }

        if (gui.requestParallel && !mt.isRunning()) {
            sa.config = gui.saConfig;
            sa.temperature = gui.saConfig.initialTemp; 
            // Launch parallel SA in a background thread
            std::thread([&sa, &mt, &gui]() {
                mt.runParallel(sa, gui.threadCount, 500000); 
            }).detach();
        }

        // --- Run SA batch (non-blocking, per frame) ---
        static bool wasRunning = false;
        static double lastRouteUpdateTime = 0.0;
        if (sa.isRunning || mt.isRunning()) {
            wasRunning = true;
            if (sa.isRunning) {
                sa.runBatch(gui.stepsPerFrame);
                sa.getLatestNodes(nodes);
                markRoutingDirty();
            }
            
            // Thread-safe update from SA internal state
            if (mt.isRunning()) mt.getLatestNodes(sa, nodes);
            else sa.getLatestNodes(nodes);
            markRoutingDirty();

            gui.isStale = true;
            const double now = GetTime();
            const double routeUpdateIntervalSec = mt.isRunning() ? 0.20 : 0.08;
            if (now - lastRouteUpdateTime >= routeUpdateIntervalSec) {
                updateRoutes();
                lastRouteUpdateTime = now;
            }

            // Auto-Shrink logic (Main thread oversees this to avoid grid races)
            if (gui.autoShrink) {
                float overlap = sa.calcOverlapArea();
                float oob = grid.calcOutOfBoundsPenalty(nodes);

                if (overlap == 0 && oob == 0 && sa.currentState.curUnrouted == 0 && sa.currentState.curPowerPenalty == 0) {
                    // Try to shrink width or height (alternate fairly every 200 iterations)
                    if (grid.width > 5 && grid.height > 5) {
                        int iter = sa.iterationCount.load();
                        if ((iter / 200) % 2 == 0) grid.width--;
                        else grid.height--;
                        
                        gui.gridWidth = grid.width;
                        gui.gridHeight = grid.height;
                        sa.refreshState(); // Recalculate with new grid
                        markRoutingDirty();

                        // Since we shrunk, the current valid state (if overlap==0) is the new Best Valid for these dimensions
                        if (sa.currentState.curOverlap == 0 && sa.currentState.curOOB == 0 && sa.currentState.curUnrouted == 0 && sa.currentState.curPowerPenalty == 0) {
                            sa.bestState = sa.currentState;
                            sa.bestGridWidth = grid.width;
                            sa.bestGridHeight = grid.height;
                            sa.bestStateIsStale = false; // Fresh valid state
                        }
                    }
                }
            }
        }
        
        if (gui.boundsChanged) {
            grid.width = gui.gridWidth;
            grid.height = gui.gridHeight;
            // Only reheat if moving from a "working" (valid) state to potentially invalid
            if (sa.currentState.curOverlap == 0 && sa.currentState.curOOB == 0 && (sa.isRunning || mt.isRunning())) {
                sa.temperature = std::max(sa.temperature * 2.0f, sa.config.initialTemp);
            }
            sa.syncState(nodes, routedNets); // Ensure OOB and stats are updated for new grid size
            markRoutingDirty();
            gui.boundsChanged = false;
        } else if (!sa.isRunning) {
            lastRouteUpdateTime = 0.0;
            if (wasRunning) {
                wasRunning = false;
                // SA just finished. Run LP compaction if valid
                applyLPAndShrink();
            }
            updateRoutes();
            gui.gridWidth = grid.width;
            gui.gridHeight = grid.height;

            // Permanently update net ports if changed (auto-optimize port swaps)
            bool portChanged = false;
            for (const auto& rNet : routedNets) {
                if (rNet.success && rNet.netIdx >= 0 && rNet.netIdx < (int)nets.size()) {
                    if (nets[rNet.netIdx].srcPortIdx != rNet.srcPortIdx || nets[rNet.netIdx].dstPortIdx != rNet.dstPortIdx) {
                        nets[rNet.netIdx].srcPortIdx = rNet.srcPortIdx;
                        nets[rNet.netIdx].dstPortIdx = rNet.dstPortIdx;
                        portChanged = true;
                    }
                }
            }
            if (portChanged) markRoutingDirty();
        }

        if (gui.requestUndo) {
            sa.restoreSnapshot();
        }

        // --- Interactive mouse controls ---
        auto res = appWindow.handleInteraction(nodes, gui.panelRect);

        if (res.nodeDeleted) {
            int delId = res.targetNodeId;
            nets.erase(std::remove_if(nets.begin(), nets.end(),
                [delId](const LogicNet& net) { return net.srcId == delId || net.dstId == delId; }
            ), nets.end());
            nodes.erase(nodes.begin() + res.targetNodeIdx);
            
            sa.invalidateBestState();
            refreshOptimizer();
        } else if (res.nodeMoved) {
            sa.invalidateBestState();
            sa.syncState(nodes); // Keep basic stats up to date while dragging
            gui.isStale = true;
            markRoutingDirty();
        }

        // Process drag-and-drop connections
        if (processConnectionRequest(nodes, nets, appWindow.reqConnect)) {
            sa.invalidateBestState();
            refreshOptimizer();
        }

        // Process deletion of connections via right-click
        if (processDeleteRequest(nodes, nets, appWindow.reqDelete)) {
            sa.invalidateBestState();
            refreshOptimizer();
        }

        // Process rotation of facility via right-click
        if (processRotateRequest(nodes, appWindow.reqRotate)) {
            sa.invalidateBestState();
            refreshOptimizer();
        }

        // --- Render ---
        appWindow.beginFrame();

        BeginMode2D(appWindow.camera);
        {
            appWindow.drawGrid(grid);
            appWindow.drawConnections(nodes, nets, routedNets);
            appWindow.drawRoutes(routedNets);
            appWindow.drawFacilities(nodes);
            
            if (!gui.dragFacilityId.empty()) {
                appWindow.drawDragPreview(gui.dragFacilityId);
            }
        }
        EndMode2D();

        // ImGui overlay
        rlImGuiBegin();
        gui.render(sa, mt, grid, nodes, nets, routedNets);
        rlImGuiEnd();

        appWindow.endFrame();
    }

    // Cleanup
    rlImGuiShutdown();
    appWindow.shutdown();

    return 0;
}
