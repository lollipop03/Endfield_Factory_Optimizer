/**
 * @file GuiRunner.cpp
 * @brief GUI mode implementation with Raylib and ImGui integration using shared OptimizerSession
 */

#include "native-gui/GuiRunner.h"
#include "native-gui/AppWindow.h"
#include "native-gui/ImGuiLayer.h"
#include "core/GameData.h"
#include "core/Debug.h"
#include "optimizer/StateHelpers.h"

#include "raylib.h"
#include "imgui.h"
#include "rlImGui.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace OptimizerHelpers;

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
    gui.autoManagePylons = args.autoManagePylons;
    if (args.threadsSpecified && args.threads > 0) {
        gui.threadCount = std::clamp(args.threads, Defaults::MIN_GUI_THREADS, Defaults::MAX_GUI_THREADS);
    }
    std::snprintf(gui.filename, sizeof(gui.filename), "%s", args.inputFile.c_str());

    session.initEmpty(gui.gridWidth, gui.gridHeight);
    session.autoShrink = gui.autoShrink;
    session.enableLP = gui.enableLP;
    session.autoManagePylons = gui.autoManagePylons;
    session.maxIterations = args.iterations;
    session.sa.config = gui.saConfig;
    session.sa.temperature = gui.saConfig.initialTemp;

    if (args.regionOverride == static_cast<int>(RegionMode::ValleyIV)) {
        gui.ioLineConfig.region = RegionMode::ValleyIV;
        session.ioLineConfig.region = RegionMode::ValleyIV;
    } else if (args.regionOverride == static_cast<int>(RegionMode::Wolong)) {
        gui.ioLineConfig.region = RegionMode::Wolong;
        session.ioLineConfig.region = RegionMode::Wolong;
    }
    if (args.waterSidesSpecified) {
        gui.ioLineConfig.waterSides = args.waterSides;
        session.ioLineConfig.waterSides = args.waterSides;
    }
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
        const std::array<bool, 4>* waterSidesOverride = args.waterSidesSpecified ? &args.waterSides : nullptr;
        if (session.loadLayout(args.inputFile, widthOverride, heightOverride,
                               args.northIO, args.westIO, args.regionOverride, waterSidesOverride)) {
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
        session.autoManagePylons = gui.autoManagePylons;
        if (!session.isOptimizing()) {
            session.sa.config.enableDynamicPorts = gui.saConfig.enableDynamicPorts;
        }

        // --- Handle GUI actions ---
        if (gui.requestAddFacility) {
            Vector2 worldPos = GetScreenToWorld2D(gui.dropPos, appWindow.camera);
            int gx = static_cast<int>(std::round(worldPos.x / AppWindow::CELL_SIZE));
            int gy = static_cast<int>(std::round(worldPos.y / AppWindow::CELL_SIZE));
            session.addFacility(gui.dragFacilityId, gx, gy);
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
            if (session.removeFacility(res.targetNodeId)) {
                gui.isStale = true;
            }
        } else if (res.nodeMoved) {
            // Node movement is NOT a structural change - bestState remains valid
            session.sa.syncState(session.nodes);
            markRoutingDirty();
        }

        // Process drag-and-drop connections
        if (appWindow.reqConnect.active()) {
            const auto req = appWindow.reqConnect;
            appWindow.reqConnect.clear();
            if (req.srcNodeIdx >= 0 && req.srcNodeIdx < static_cast<int>(session.nodes.size()) &&
                req.dstNodeIdx >= 0 && req.dstNodeIdx < static_cast<int>(session.nodes.size())) {
                if (session.addConnection(session.nodes[req.srcNodeIdx].id, req.srcPortIdx,
                                          session.nodes[req.dstNodeIdx].id, req.dstPortIdx)) {
                    gui.isStale = true;
                }
            }
        }

        // Process deletion of connections via right-click
        if (appWindow.reqDelete.active()) {
            const auto req = appWindow.reqDelete;
            appWindow.reqDelete.clear();
            if (req.nodeIdx >= 0 && req.nodeIdx < static_cast<int>(session.nodes.size())) {
                if (session.removeConnectionsOnPort(session.nodes[req.nodeIdx].id, req.portIdx, req.isOutput)) {
                    gui.isStale = true;
                }
            }
        }

        // Process rotation of facility via right-click
        if (appWindow.reqRotate.active()) {
            const auto req = appWindow.reqRotate;
            appWindow.reqRotate.clear();
            if (req.nodeIdx >= 0 && req.nodeIdx < static_cast<int>(session.nodes.size())) {
                if (session.rotateFacility(session.nodes[req.nodeIdx].id)) {
                    gui.isStale = true;
                }
            }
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
