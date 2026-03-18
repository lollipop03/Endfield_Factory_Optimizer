#include "Core/GameData.h"
#include "Core/BlueprintParser.h"
#include "Optimizer/FixedOutlineGrid.h"
#include "Optimizer/CompactorSA.h"
#include "GUI/AppWindow.h"
#include "GUI/ImGuiLayer.h"

#include "raylib.h"
#include "imgui.h"
#include "rlImGui.h"

int main() {
    // Initialize game data singleton
    GameData::instance();

    // Window & Camera
    AppWindow appWindow;
    appWindow.init();

    // Setup ImGui
    rlImGuiSetup(true); // true = dark theme

    // State
    std::vector<FacilityNode> nodes;
    std::vector<LogicNet> nets;
    FixedOutlineGrid grid(30, 30);
    CompactorSA sa;
    ImGuiLayer gui;

    // Generate an initial mock layout
    {
        auto layout = BlueprintParser::generateMockLayout(gui.nodeCount, grid.width * 2, grid.height * 2);
        nodes = std::move(layout.nodes);
        nets = std::move(layout.nets);
        sa.init(nodes, nets, grid);
    }

    // Main loop
    while (!appWindow.shouldClose()) {
        // --- Handle GUI actions ---
        if (gui.requestGenerate) {
            sa.stop();
            grid.width = gui.gridWidth;
            grid.height = gui.gridHeight;
            auto layout = BlueprintParser::generateMockLayout(gui.nodeCount, grid.width * 2, grid.height * 2);
            nodes = std::move(layout.nodes);
            nets = std::move(layout.nets);
            sa.temperature = gui.initialTemp;
            sa.coolingRate = gui.coolingRate;
            sa.alpha = gui.alpha;
            sa.beta = gui.beta;
            sa.gamma = gui.gamma;
            sa.init(nodes, nets, grid);
        }
        if (gui.requestStart) {
            grid.width = gui.gridWidth;
            grid.height = gui.gridHeight;
            sa.temperature = gui.initialTemp;
            sa.coolingRate = gui.coolingRate;
            sa.alpha = gui.alpha;
            sa.beta = gui.beta;
            sa.gamma = gui.gamma;
            sa.start();
        }
        if (gui.requestStop) {
            sa.stop();
        }
        if (gui.requestReset) {
            sa.reset();
        }
        if (gui.requestApplyBest) {
            if (!sa.bestState.empty()) {
                nodes = sa.bestState;
                sa.currentEnergy = sa.bestEnergy;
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
                sa.init(nodes, nets, grid);
            }
        }

        // --- Run SA batch (non-blocking, per frame) ---
        if (sa.isRunning) {
            sa.runBatch(gui.stepsPerFrame);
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

        if (appWindow.draggedNodeId != -1) {
            if (nodes[appWindow.draggedNodeId].x != oldX || nodes[appWindow.draggedNodeId].y != oldY) {
                gui.isStale = true;
            }
        }

        // --- Render ---
        appWindow.beginFrame();

        BeginMode2D(appWindow.camera);
        {
            appWindow.drawGrid(grid);
            appWindow.drawConnections(nodes, nets);
            appWindow.drawFacilities(nodes);
        }
        EndMode2D();

        // ImGui overlay
        rlImGuiBegin();
        gui.render(sa, grid, nodes, nets);
        rlImGuiEnd();

        appWindow.endFrame();
    }

    // Cleanup
    rlImGuiShutdown();
    appWindow.shutdown();

    return 0;
}
