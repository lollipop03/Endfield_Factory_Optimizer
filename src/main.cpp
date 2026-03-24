#include "Core/GameData.h"
#include "Core/BlueprintParser.h"
#include "Optimizer/FixedOutlineGrid.h"
#include "Optimizer/CompactorSA.h"
#include "Optimizer/CompactorLP.h"
#include "Optimizer/Router.h"
#include "GUI/AppWindow.h"
#include "GUI/ImGuiLayer.h"

#include "raylib.h"
#include "imgui.h"
#include "rlImGui.h"
#include <thread>
#include <algorithm>

// Constant for headless initialization steps
const int HEADLESS_STEPS = 50;

int main() {
    // Initialize game data singleton
    GameData::instance();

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
    ImGuiLayer gui;
    std::vector<RoutedNet> routedNets;

    // Generate an initial mock layout
    {
        auto layout = BlueprintParser::generateMockLayout(gui.nodeCount, grid.width * 2, grid.height * 2);
        nodes = std::move(layout.nodes);
        nets = std::move(layout.nets);
        sa.init(nodes, nets, grid);
        sa.runHeadless(HEADLESS_STEPS);
    }
    auto applyLPAndShrink = [&]() {
        if (gui.enableLP) {
            float overlap = sa.calcOverlapArea();
            float oob = grid.calcOutOfBoundsPenalty(nodes);
            float conn = sa.calcConnectionPenalty();
            
            if (overlap == 0 && oob == 0 && conn == 0) {
            CompactorLP::compact(nodes, nets);
            
            if (gui.autoShrink) {
                int maxX = 0, maxY = 0;
                for (const auto& n : nodes) {
                    maxX = std::max(maxX, n.x + n.getW());
                    maxY = std::max(maxY, n.y + n.getH());
                }
                if (maxX > 0) grid.width = maxX;
                if (maxY > 0) grid.height = maxY;
            }
            
            sa.refreshState();
            sa.bestValidState = nodes;
            sa.bestState = nodes;
            }
        }

        // ALWAYS recalculate routing to match the updated nodes!
        routedNets = Router::routeAll(nodes, nets, grid.width, grid.height, gui.saConfig.zeta, gui.saConfig.eta);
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
            
            sa.init(nodes, nets, grid);
            gui.isStale = true;
            routedNets = Router::routeAll(nodes, nets, grid.width, grid.height, gui.saConfig.zeta, gui.saConfig.eta);
            
            gui.nodeCount++; // Increment node count for display/generation
            gui.requestAddFacility = false;
            gui.dragFacilityId = "";
        }
        if (gui.requestGenerate) {
            sa.stop();
            grid.width = gui.gridWidth;
            grid.height = gui.gridHeight;
            auto layout = BlueprintParser::generateMockLayout(gui.nodeCount, grid.width * 2, grid.height * 2);
            nodes = std::move(layout.nodes);
            nets = std::move(layout.nets);
            routedNets.clear(); // Clear any old pipes from visualization
            sa.temperature = gui.saConfig.initialTemp;
            sa.config = gui.saConfig;
            sa.init(nodes, nets, grid);

            if (gui.preOptimize) {
                sa.runHeadless(HEADLESS_STEPS);
            }
            applyLPAndShrink();
            gui.requestGenerate = false;
            gui.gridWidth = grid.width;
            gui.gridHeight = grid.height;
        }
        if (gui.requestStart) {
            grid.width = gui.gridWidth;
            grid.height = gui.gridHeight;
            sa.temperature = gui.saConfig.initialTemp;
            sa.config = gui.saConfig;
            sa.start();
            gui.requestStart = false;
        }
        if (gui.requestStop) {
            sa.stop();
            gui.requestStop = false;
        }
        if (gui.requestReset) {
            sa.reset();
            gui.requestReset = false;
        }
        if (gui.requestApplyBest) {
            if (!sa.bestState.empty()) {
                nodes = sa.bestState;
                sa.currentEnergy = sa.bestEnergy;
            }
            gui.requestApplyBest = false;
        }
        if (gui.requestSave) {
            BlueprintParser::saveLayout({nodes, nets}, gui.filename);
            gui.requestSave = false;
        }
        if (gui.requestLoad) {
            BlueprintParser::Layout layout;
            if (BlueprintParser::loadLayout(layout, gui.filename)) {
                sa.stop();
                nodes = std::move(layout.nodes);
                nets = std::move(layout.nets);
                sa.init(nodes, nets, grid);
            }
            gui.requestLoad = false;
        }

        if (gui.requestParallel && !sa.isParallelRunning) {
            sa.config = gui.saConfig;
            sa.threadCount = gui.threadCount;
            sa.temperature = gui.saConfig.initialTemp; 
            // Launch parallel SA in a background thread
            std::thread([&sa, &gui]() {
                sa.runParallel(gui.threadCount, 500000); // Higher step count for parallel
            }).detach();
            gui.requestParallel = false;
        }

        // --- Run SA batch (non-blocking, per frame) ---
        static bool wasRunning = false;
        if (sa.isRunning || sa.isParallelRunning) {
            wasRunning = true;
            if (sa.isRunning) {
                sa.runBatch(gui.stepsPerFrame);
            }
            
            // Thread-safe update from SA internal state
            sa.getLatestNodes(nodes);

            gui.isStale = true;
            routedNets = Router::routeAll(nodes, nets, grid.width, grid.height, gui.saConfig.zeta, gui.saConfig.eta);

            // Auto-Shrink logic (Main thread oversees this to avoid grid races)
            if (gui.autoShrink) {
                float overlap = sa.calcOverlapArea();
                float oob = grid.calcOutOfBoundsPenalty(nodes);
                float spacing = sa.calcConnectionPenalty();

                if (overlap == 0 && oob == 0 && spacing == 0 && sa.curUnrouted == 0) {
                    // Try to shrink width or height
                    if (grid.width > 5 && grid.height > 5) {
                        if (sa.iterationCount.load() % 200 == 0) grid.width--;
                        else grid.height--;
                        
                        gui.gridWidth = grid.width;
                        gui.gridHeight = grid.height;
                        sa.refreshState(); // Recalculate with new grid

                        // Since we shrunk, the current valid state (if overlap==0) is the new Best Valid for these dimensions
                        if (sa.curOverlap == 0 && sa.curOOB == 0 && sa.curUnrouted == 0) {
                            sa.bestValidState = sa.workingNodes;
                            sa.bestValidEnergy = sa.currentEnergy;
                            sa.bestValidGridWidth = grid.width;
                            sa.bestValidGridHeight = grid.height;
                        }
                    }
                }
            }
        }
        
        if (gui.boundsChanged) {
            grid.width = gui.gridWidth;
            grid.height = gui.gridHeight;
            sa.temperature = std::max(sa.temperature * 10.0f, sa.config.initialTemp);
            gui.boundsChanged = false;
        } else if (!sa.isRunning) {
            if (wasRunning) {
                wasRunning = false;
                // SA just finished. Run LP compaction if valid
                applyLPAndShrink();
            }
            gui.gridWidth = grid.width;
            gui.gridHeight = grid.height;
        }

        if (gui.requestUndo) {
            sa.restoreSnapshot();
            gui.requestUndo = false;
        }

        // --- Interactive mouse controls ---
        int oldX = -1, oldY = -1;
        if (appWindow.draggedNodeId != -1) {
            oldX = nodes[appWindow.draggedNodeId].x;
            oldY = nodes[appWindow.draggedNodeId].y;
        }

        appWindow.handleInteraction(nodes);

        if (appWindow.releasedNodeId != -1) {
            Vector2 mouseScreen = GetMousePosition();
            bool droppedOnUI = (mouseScreen.x >= 10 && mouseScreen.x <= 360 && mouseScreen.y >= 10 && mouseScreen.y <= 710);
            if (droppedOnUI) { // Deleted by dropping on UI
                int delId = appWindow.releasedNodeId;
                nets.erase(std::remove_if(nets.begin(), nets.end(),
                    [delId](const LogicNet& net) { return net.srcId == delId || net.dstId == delId; }
                ), nets.end());
                for (auto& net : nets) {
                    if (net.srcId > delId) net.srcId--;
                    if (net.dstId > delId) net.dstId--;
                }
                nodes.erase(nodes.begin() + delId);
                
                if (gui.nodeCount > 0) gui.nodeCount--;
                sa.init(nodes, nets, grid);
                gui.isStale = true;
                routedNets = Router::routeAll(nodes, nets, grid.width, grid.height, gui.saConfig.zeta, gui.saConfig.eta);
            } else if (oldX != -1 && (nodes[appWindow.releasedNodeId].x != oldX || nodes[appWindow.releasedNodeId].y != oldY)) {
                gui.isStale = true;
                routedNets = Router::routeAll(nodes, nets, grid.width, grid.height, gui.saConfig.zeta, gui.saConfig.eta);
            }
        } else if (appWindow.draggedNodeId != -1) {
            if (nodes[appWindow.draggedNodeId].x != oldX || nodes[appWindow.draggedNodeId].y != oldY) {
                gui.isStale = true;
                routedNets = Router::routeAll(nodes, nets, grid.width, grid.height, gui.saConfig.zeta, gui.saConfig.eta);
            }
        }

        // Process drag-and-drop connections
        if (appWindow.requestConnectSrc != -1 && appWindow.requestConnectDst != -1) {
            int s = appWindow.requestConnectSrc;
            int d = appWindow.requestConnectDst;
            appWindow.requestConnectSrc = -1;
            appWindow.requestConnectDst = -1;

            if (s >= 0 && s < (int)nodes.size() && d >= 0 && d < (int)nodes.size() && s != d) {
                bool exists = false;
                for (const auto& net : nets) {
                    if (net.srcId == s && net.dstId == d) { exists = true; break; }
                }
                if (!exists) {
                    LogicNet newNet;
                    newNet.srcId = s;
                    newNet.dstId = d;
                    newNet.itemId = "manual_link";
                    
                    const auto* srcRecipe = GameData::instance().getRecipe(nodes[s].recipeId);
                    const auto* dstRecipe = GameData::instance().getRecipe(nodes[d].recipeId);
                    if (srcRecipe && dstRecipe) {
                        for (const auto& out : srcRecipe->outputs) {
                            bool found = false;
                            for (const auto& in : dstRecipe->inputs) {
                                if (in.itemId == out.itemId) {
                                    newNet.itemId = out.itemId;
                                    found = true; break;
                                }
                            }
                            if (found) break;
                        }
                    }
                    
                    nets.push_back(newNet);
                    nodes[s].connectedNodeIds.push_back(d);
                    nodes[d].connectedNodeIds.push_back(s);
                    
                    sa.stop();
                    sa.init(nodes, nets, grid);
                    gui.isStale = true;
                    routedNets = Router::routeAll(nodes, nets, grid.width, grid.height, gui.saConfig.zeta, gui.saConfig.eta);
                }
            }
        }

        // --- Render ---
        appWindow.beginFrame();

        BeginMode2D(appWindow.camera);
        {
            appWindow.drawGrid(grid);
            appWindow.drawConnections(nodes, nets);
            appWindow.drawRoutes(routedNets);
            appWindow.drawFacilities(nodes);
            
            if (!gui.dragFacilityId.empty()) {
                appWindow.drawDragPreview(gui.dragFacilityId);
            }
        }
        EndMode2D();

        // ImGui overlay
        rlImGuiBegin();
        gui.render(sa, grid, nodes, nets, routedNets);
        rlImGuiEnd();

        appWindow.endFrame();
    }

    // Cleanup
    rlImGuiShutdown();
    appWindow.shutdown();

    return 0;
}
