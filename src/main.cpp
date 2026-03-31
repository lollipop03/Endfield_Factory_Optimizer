#include "Core/GameData.h"
#include "Core/BlueprintParser.h"
#include "Optimizer/FixedOutlineGrid.h"
#include "Optimizer/CompactorSA.h"
#include "Optimizer/CompactorLP.h"
#include "Optimizer/Router.h"
#include "GUI/AppWindow.h"
#include "GUI/ImGuiLayer.h"
#include "Optimizer/CompactorMT.h"

#include "raylib.h"
#include "imgui.h"
#include "rlImGui.h"
#include <thread>
#include <algorithm>

static bool processConnectionRequest(std::vector<FacilityNode>& nodes, std::vector<LogicNet>& nets, AppWindow::ConnectRequest& req) {
    if (!req.active()) return false;

    int sIdx = req.srcNodeIdx;
    int dIdx = req.dstNodeIdx;
    int sPort = req.srcPortIdx;
    int dPort = req.dstPortIdx;
    req.clear();

    if (sIdx >= 0 && sIdx < (int)nodes.size() && dIdx >= 0 && dIdx < (int)nodes.size() && sIdx != dIdx) {
        int sId = nodes[sIdx].id;
        int dId = nodes[dIdx].id;
        bool exists = false;
        for (const auto& net : nets) {
            if (net.srcId == sId && net.dstId == dId && net.srcPortIdx == sPort && net.dstPortIdx == dPort) { 
                exists = true; 
                break; 
            }
        }
        if (!exists) {
            LogicNet newNet;
            newNet.srcId = sId;
            newNet.dstId = dId;
            newNet.srcPortIdx = sPort;
            newNet.dstPortIdx = dPort;
            newNet.itemId = "manual_link";
            
            const auto* srcRecipe = GameData::instance().getRecipe(nodes[sIdx].recipeId);
            const auto* dstRecipe = GameData::instance().getRecipe(nodes[dIdx].recipeId);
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
            nodes[sIdx].connectedNodeIds.push_back(dId);
            nodes[dIdx].connectedNodeIds.push_back(sId);
            return true;
        }
    }
    return false;
}

static bool processDeleteRequest(std::vector<FacilityNode>& nodes, std::vector<LogicNet>& nets, AppWindow::DeleteRequest& req) {
    if (!req.active()) return false;

    int nIdx = req.nodeIdx;
    int pIdx = req.portIdx;
    bool isOut = req.isOutput;
    req.clear();

    if (nIdx >= 0 && nIdx < (int)nodes.size()) {
        int facId = nodes[nIdx].id;
        std::vector<LogicNet> toDelete;
        
        auto it = std::remove_if(nets.begin(), nets.end(), [&](const LogicNet& net) {
            bool match = isOut ? (net.srcId == facId && net.srcPortIdx == pIdx) 
                               : (net.dstId == facId && net.dstPortIdx == pIdx);
            if (match) toDelete.push_back(net);
            return match;
        });
        
        if (it != nets.end()) {
            nets.erase(it, nets.end());
            for (const auto& dnet : toDelete) {
                for (auto& node : nodes) {
                    if (node.id == dnet.srcId) {
                        auto rit = std::find(node.connectedNodeIds.begin(), node.connectedNodeIds.end(), dnet.dstId);
                        if (rit != node.connectedNodeIds.end()) node.connectedNodeIds.erase(rit);
                    }
                    if (node.id == dnet.dstId) {
                        auto rit = std::find(node.connectedNodeIds.begin(), node.connectedNodeIds.end(), dnet.srcId);
                        if (rit != node.connectedNodeIds.end()) node.connectedNodeIds.erase(rit);
                    }
                }
            }
            return true;
        }
    }
    return false;
}

static bool processRotateRequest(std::vector<FacilityNode>& nodes, AppWindow::RotateRequest& req) {
    if (!req.active()) return false;

    int nIdx = req.nodeIdx;
    req.clear();

    if (nIdx >= 0 && nIdx < (int)nodes.size()) {
        nodes[nIdx].rotation = (nodes[nIdx].rotation + 90) % 360;
        return true;
    }
    return false;
}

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
    CompactorMT mt;
    ImGuiLayer gui;
    std::vector<RoutedNet> routedNets;

    // Start with empty layout
    sa.init(nodes, nets, grid);

    auto updateRoutes = [&]() {
        routedNets = Router::routeAll(nodes, nets, grid.width, grid.height, gui.saConfig.zeta, gui.saConfig.eta, gui.saConfig.enableDynamicPorts);
        if (!sa.isRunning && !mt.isRunning()) {
            sa.syncState(nodes, routedNets);
        }
    };

    auto refreshOptimizer = [&]() {
        sa.stop();
        mt.stop();
        sa.init(nodes, nets, grid);
        gui.isStale = true;
        updateRoutes();
    };

    auto applyLPAndShrink = [&]() {
        if (gui.enableLP) {
            float overlap = sa.calcOverlapArea();
            float oob = grid.calcOutOfBoundsPenalty(nodes);
            
            if (overlap == 0 && oob == 0) {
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
            
            sa.syncState(nodes, routedNets);
            sa.bestValidState = sa.currentState;
            sa.bestState = sa.currentState;
            }
        }

        // ALWAYS recalculate routing to match the updated nodes!
        updateRoutes();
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
            
            sa.invalidateBestValidState();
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
            
            // Auto-restore grid to bestValidState if current state is invalid
            if (sa.hasBestValidState()) {
                bool currentInvalid = (sa.currentState.curOverlap > 0 || 
                                       sa.currentState.curOOB > 0 || 
                                       sa.currentState.curUnrouted > 0 ||
                                       sa.currentState.curPowerPenalty > 0);
                
                bool gridMismatch = (grid.width != sa.bestValidGridWidth || 
                                     grid.height != sa.bestValidGridHeight);
                
                if (currentInvalid && gridMismatch) {
                    // Restore grid to bestValidState dimensions
                    grid.width = sa.bestValidGridWidth;
                    grid.height = sa.bestValidGridHeight;
                    gui.gridWidth = grid.width;
                    gui.gridHeight = grid.height;
                    
                    // Restore nodes to bestValidState
                    nodes = sa.bestValidState.nodes;
                    sa.currentState = sa.bestValidState;
                    updateRoutes();
                    sa.refreshState();
                }
            }
        }
        if (gui.requestReset) {
            sa.reset();
        }
        if (gui.requestApplyBest) {
            bool applied = false;
            
            // Prioritize bestValidState (fully valid) over bestState (lowest energy)
            if (sa.hasBestValidState()) {
                // Apply bestValidState (zero overlaps, OOB, and routing failures)
                nodes = sa.bestValidState.nodes;
                sa.currentState = sa.bestValidState;
                
                // Restore grid dimensions from when bestValidState was saved
                if (sa.bestValidGridWidth > 0 && sa.bestValidGridHeight > 0) {
                    grid.width = sa.bestValidGridWidth;
                    grid.height = sa.bestValidGridHeight;
                    gui.gridWidth = grid.width;
                    gui.gridHeight = grid.height;
                }
                applied = true;
            } 
            else if (!sa.bestState.nodes.empty()) {
                // Fallback: apply bestState (lowest energy, may be invalid)
                nodes = sa.bestState.nodes;
                sa.currentState = sa.bestState;
                
                if (sa.currentState.gridW > 0) {
                    grid.width = sa.currentState.gridW;
                    grid.height = sa.currentState.gridH;
                    gui.gridWidth = grid.width;
                    gui.gridHeight = grid.height;
                }
                applied = true;
            }
            
            if (applied) {
                // Recalculate routing and refresh state
                updateRoutes();
                sa.refreshState();
                gui.isStale = false;
            }
        }
        if (gui.requestSave) {
            BlueprintParser::saveLayout({nodes, nets}, gui.filename);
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
        if (sa.isRunning || mt.isRunning()) {
            wasRunning = true;
            if (sa.isRunning) {
                sa.runBatch(gui.stepsPerFrame);
            }
            
            // Thread-safe update from SA internal state
            if (mt.isRunning()) mt.getLatestNodes(sa, nodes);
            else sa.getLatestNodes(nodes);

            gui.isStale = true;
            updateRoutes();

            // Auto-Shrink logic (Main thread oversees this to avoid grid races)
            if (gui.autoShrink) {
                float overlap = sa.calcOverlapArea();
                float oob = grid.calcOutOfBoundsPenalty(nodes);

                if (overlap == 0 && oob == 0 && sa.currentState.curUnrouted == 0 && sa.currentState.curPowerPenalty == 0) {
                    // Try to shrink width or height (alternate fairly every 200 iterations)
                    if (grid.width > 5 && grid.height > 5) {
                        long long iter = sa.iterationCount.load();
                        if ((iter / 200) % 2 == 0) grid.width--;
                        else grid.height--;
                        
                        gui.gridWidth = grid.width;
                        gui.gridHeight = grid.height;
                        sa.refreshState(); // Recalculate with new grid

                        // Since we shrunk, the current valid state (if overlap==0) is the new Best Valid for these dimensions
                        if (sa.currentState.curOverlap == 0 && sa.currentState.curOOB == 0 && sa.currentState.curUnrouted == 0 && sa.currentState.curPowerPenalty == 0) {
                            sa.bestValidState = sa.currentState;
                            sa.bestValidGridWidth = grid.width;
                            sa.bestValidGridHeight = grid.height;
                            sa.bestValidStateIsStale = false; // Fresh valid state
                        }
                    }
                }
            }
        }
        
        if (gui.boundsChanged) {
            grid.width = gui.gridWidth;
            grid.height = gui.gridHeight;
            // Only reheat if moving from a "working" (valid) state to potentially invalid
            if (sa.currentState.curOverlap == 0 && sa.currentState.curOOB == 0) {
                sa.temperature = std::max(sa.temperature * 10.0f, sa.config.initialTemp);
            }
            sa.syncState(nodes, routedNets); // Ensure OOB and stats are updated for new grid size
            gui.boundsChanged = false;
        } else if (!sa.isRunning) {
            if (wasRunning) {
                wasRunning = false;
                // SA just finished. Run LP compaction if valid
                applyLPAndShrink();
            }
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
            if (portChanged) gui.isStale = true;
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
            
            sa.invalidateBestValidState();
            refreshOptimizer();
        } else if (res.nodeMoved) {
            sa.invalidateBestValidState();
            sa.syncState(nodes); // Keep basic stats up to date while dragging
            gui.isStale = true;
            updateRoutes();
        }

        // Process drag-and-drop connections
        if (processConnectionRequest(nodes, nets, appWindow.reqConnect)) {
            sa.invalidateBestValidState();
            refreshOptimizer();
        }

        // Process deletion of connections via right-click
        if (processDeleteRequest(nodes, nets, appWindow.reqDelete)) {
            sa.invalidateBestValidState();
            refreshOptimizer();
        }

        // Process rotation of facility via right-click
        if (processRotateRequest(nodes, appWindow.reqRotate)) {
            sa.invalidateBestValidState();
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
