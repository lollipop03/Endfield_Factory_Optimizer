/**
 * @file GuiRunner.cpp
 * @brief GUI mode implementation with Raylib and ImGui integration using shared OptimizerSession
 */

#include "GuiRunner.h"
#include "AppWindow.h"
#include "ImGuiLayer.h"
#include "EventHandlers.h"
#include "Core/GameData.h"
#include "Core/Debug.h"
#include "Optimizer/StateHelpers.h"

#include "raylib.h"
#include "imgui.h"
#include "rlImGui.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace OptimizerHelpers;
using namespace GUIHandlers;

namespace GUI {

int run(const CLI::Arguments& args) {
    // Window & Camera
    AppWindow appWindow;
    appWindow.init();

    // Shared optimizer session + GUI control layer
    OptimizerSession session;
    ImGuiLayer gui;

    // Apply CLI arguments to GUI/session defaults (same hyperparameters as headless mode)
    gui.gridWidth = args.gridWidth;
    gui.gridHeight = args.gridHeight;
    gui.saConfig.initialTemp = args.initialTemp;
    gui.saConfig.coolingRate = args.coolingRate;
    gui.saConfig.enableDynamicPorts = args.enableDynamicPorts;
    gui.autoShrink = args.autoShrink;
    gui.enableLP = args.enableLP;
    if (args.threadsSpecified && args.threads > 0) {
        gui.threadCount = std::clamp(args.threads, Defaults::MIN_GUI_THREADS, Defaults::MAX_GUI_THREADS);
    }
    std::snprintf(gui.filename, sizeof(gui.filename), "%s", args.inputFile.c_str());

    session.initEmpty(gui.gridWidth, gui.gridHeight);
    session.autoShrink = gui.autoShrink;
    session.enableLP = gui.enableLP;
    session.maxIterations = args.iterations;
    session.sa.config = gui.saConfig;
    session.sa.temperature = gui.saConfig.initialTemp;

    if (args.northIO >= 0) {
        gui.ioLineConfig.lengths[IOLineConfig::DIR_N] = args.northIO;
        session.ioLineConfig.lengths[IOLineConfig::DIR_N] = args.northIO;
    }
    if (args.westIO >= 0) {
        gui.ioLineConfig.lengths[IOLineConfig::DIR_W] = args.westIO;
        session.ioLineConfig.lengths[IOLineConfig::DIR_W] = args.westIO;
    }

    if (args.inputFileSpecified) {
        const int widthOverride = args.gridWidthSpecified ? args.gridWidth : -1;
        const int heightOverride = args.gridHeightSpecified ? args.gridHeight : -1;
        if (session.loadLayout(args.inputFile, widthOverride, heightOverride, args.northIO, args.westIO)) {
            gui.gridWidth = session.grid.width;
            gui.gridHeight = session.grid.height;
            gui.ioLineConfig = session.ioLineConfig;
        }
    }

    // Center camera on initial grid
    appWindow.camera.target = {
        ((session.grid.width / 2.0f) * AppWindow::CELL_SIZE) / 2.0f,
        (session.grid.height * AppWindow::CELL_SIZE) / 2.0f
    };

    // Setup ImGui
    rlImGuiSetup(true); // true = dark theme
    ImGui::GetIO().IniFilename = nullptr; // Disable imgui.ini generation

    bool pendingIOLineUpdate = false;

    auto markRoutingDirty = [&]() {
        session.routingDirty = true;
        gui.isStale = true;
    };

    // Main loop
    while (!appWindow.shouldClose()) {
        // Keep session options synchronized with GUI checkboxes
        session.autoShrink = gui.autoShrink;
        session.enableLP = gui.enableLP;
        if (!session.isOptimizing()) {
            session.sa.config.enableDynamicPorts = gui.saConfig.enableDynamicPorts;
        }

        // --- Handle GUI actions ---
        if (gui.requestAddFacility) {
            session.stopAndJoin();
            Vector2 worldPos = GetScreenToWorld2D(gui.dropPos, appWindow.camera);
            int gx = static_cast<int>(std::round(worldPos.x / AppWindow::CELL_SIZE));
            int gy = static_cast<int>(std::round(worldPos.y / AppWindow::CELL_SIZE));
            
            FacilityNode newNode;
            int maxId = -1;
            for (const auto& n : session.nodes) if (n.id > maxId) maxId = n.id;
            newNode.id = maxId + 1;
            newNode.typeId = gui.dragFacilityId;
            newNode.x = gx;
            newNode.y = gy;
            const auto* ft = GameData::instance().getFacilityType(newNode.typeId);
            if (ft) {
                newNode.baseW = ft->gridW;
                newNode.baseH = ft->gridH;
            }
            session.nodes.push_back(newNode);

            session.refreshOptimizer(/*clearBestStates=*/true);
            gui.isStale = true;
        }
        if (gui.requestStart) {
            session.setGridDimensions(gui.gridWidth, gui.gridHeight, /*reheatIfRunning=*/false);
            session.startSingleThread(gui.saConfig);
        }
        if (gui.requestParallel && !session.isParallelRunning()) {
            session.setGridDimensions(gui.gridWidth, gui.gridHeight, /*reheatIfRunning=*/false);
            session.startParallel(gui.saConfig, gui.threadCount, session.maxIterations);
        }
        if (gui.requestStop) {
            session.stopOptimization();
            gui.gridWidth = session.grid.width;
            gui.gridHeight = session.grid.height;
            gui.isStale = true;
        }
        if (gui.requestReset) {
            session.reset();
            gui.isStale = true;
        }
        if (gui.requestApplyBest) {
            if (session.applyBestValid()) {
                gui.gridWidth = session.grid.width;
                gui.gridHeight = session.grid.height;
                gui.isStale = false;
            }
            gui.requestApplyBest = false;
        }
        if (gui.requestSave) {
            session.ioLineConfig = gui.ioLineConfig;
            session.ioLineConfig.enabled = true;
            session.saveLayout(gui.filename);
        }
        if (gui.requestLoad) {
            if (session.loadLayout(gui.filename)) {
                gui.gridWidth = session.grid.width;
                gui.gridHeight = session.grid.height;
                gui.ioLineConfig = session.ioLineConfig;
                gui.isStale = true;
            }
        }
        if (gui.requestUndo) {
            session.undo();
            gui.isStale = true;
        }

        // --- Run SA batch / MT-SA monitor (non-blocking, per frame) ---
        if (session.isOptimizing()) {
            if (session.stepOptimization(gui.stepsPerFrame, /*syncDisplayState=*/true)) {
                gui.gridWidth = session.grid.width;
                gui.gridHeight = session.grid.height;
            }
        }
        
        if (gui.boundsChanged) {
            session.setGridDimensions(gui.gridWidth, gui.gridHeight, /*reheatIfRunning=*/true);
            markRoutingDirty();
            gui.boundsChanged = false;
        }

        // Defer IO-line config updates while SA/MT-SA is active
        if (gui.ioLineConfigChanged) {
            pendingIOLineUpdate = true;
            gui.ioLineConfigChanged = false;
        }
        if (pendingIOLineUpdate && !session.isOptimizing()) {
            session.ioLineConfig = gui.ioLineConfig;
            session.ioLineConfig.enabled = true;
            session.sa.refreshState();
            gui.isStale = true;
            pendingIOLineUpdate = false;
        }

        // Handle natural optimization completion (identical post-processing to CLI)
        if (session.pollOptimizationFinished()) {
            gui.gridWidth = session.grid.width;
            gui.gridHeight = session.grid.height;
            gui.isStale = false;
        }

        // Idle routing sync & dynamic port write-back
        if (!session.isOptimizing()) {
            if (session.routingDirty) {
                session.updateRoutes();
                session.commitRoutedPorts();
            }
            gui.gridWidth = session.grid.width;
            gui.gridHeight = session.grid.height;
        }

        // --- Interactive mouse controls ---
        auto res = appWindow.handleInteraction(session.nodes, gui.panelRect);

        if (res.nodeDeleted) {
            int delId = res.targetNodeId;
            session.nets.erase(std::remove_if(session.nets.begin(), session.nets.end(),
                [delId](const LogicNet& net) { return net.srcId == delId || net.dstId == delId; }
            ), session.nets.end());
            session.nodes.erase(session.nodes.begin() + res.targetNodeIdx);
            
            session.refreshOptimizer(/*clearBestStates=*/true);
            gui.isStale = true;
        } else if (res.nodeMoved) {
            // Node movement is NOT a structural change - bestState remains valid
            session.sa.syncState(session.nodes);
            markRoutingDirty();
        }

        // Process drag-and-drop connections
        if (processConnectionRequest(session.nodes, session.nets, appWindow.reqConnect)) {
            session.refreshOptimizer(/*clearBestStates=*/true);
            gui.isStale = true;
        }

        // Process deletion of connections via right-click
        if (processDeleteRequest(session.nodes, session.nets, appWindow.reqDelete)) {
            session.refreshOptimizer(/*clearBestStates=*/true);
            gui.isStale = true;
        }

        // Process rotation of facility via right-click
        if (processRotateRequest(session.nodes, appWindow.reqRotate)) {
            // Rotation is NOT a structural change - bestState remains valid
            session.refreshOptimizer(/*clearBestStates=*/false);
            gui.isStale = true;
        }

        // --- Render ---
        appWindow.beginFrame();

        BeginMode2D(appWindow.camera);
        {
            appWindow.drawGrid(session.grid);
            appWindow.drawIOLines(gui.ioLineConfig, session.grid);
            appWindow.drawConnections(session.nodes, session.nets, session.routedNets);
            appWindow.drawRoutes(session.routedNets);
            appWindow.drawFacilities(session.nodes);
            
            if (!gui.dragFacilityId.empty()) {
                appWindow.drawDragPreview(gui.dragFacilityId);
            }
        }
        EndMode2D();

        // ImGui overlay
        rlImGuiBegin();
        gui.render(session.sa, session.mt, session.grid, session.nodes, session.nets,
                   session.routedNets, session.isParallelRunning());
        rlImGuiEnd();

        appWindow.endFrame();
    }

    // Cleanup (session destructor also safely stops/joins any active MT thread)
    session.stopAndJoin();
    rlImGuiShutdown();
    appWindow.shutdown();

    return 0;
}

} // namespace GUI
