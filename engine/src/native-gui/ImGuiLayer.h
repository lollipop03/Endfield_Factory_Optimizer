/**
 * @file ImGuiLayer.h
 * @brief Dear ImGui control panel state and rendering interface for the native GUI.
 */
#pragma once
#include "raylib.h"
#include "core/FacilityNode.h"
#include "core/LogicNet.h"
#include "core/IOLineConfig.h"
#include "optimizer/FixedOutlineGrid.h"
#include "optimizer/CompactorSA.h"
#include "optimizer/Router.h"
#include "optimizer/CompactorMT.h"
#include "optimizer/StateHelpers.h"
#include <vector>

/** @brief ImGui control panel for adjusting optimizer parameters and triggering actions. */
class ImGuiLayer {
public:
    // SA parameters (initialized from shared OptimizerHelpers::Defaults)
    CompactorSA::SAConfig saConfig;
    int stepsPerFrame = OptimizerHelpers::Defaults::STEPS_PER_FRAME;
    int threadCount = OptimizerHelpers::Defaults::DEFAULT_GUI_THREADS;
    bool requestParallel = false;

    // Grid parameters
    int gridWidth = OptimizerHelpers::Defaults::GRID_WIDTH;
    int gridHeight = OptimizerHelpers::Defaults::GRID_HEIGHT;

    // Actions requested by user
    bool requestStart = false;
    bool requestStop = false;
    bool requestReset = false;
    bool requestApplyBest = false;
    bool requestSave = false;
    bool requestLoad = false;
    bool requestUndo = false;

    // Track if current result is stale
    bool isStale = true;
    bool boundsChanged = false;
    bool autoShrink = OptimizerHelpers::Defaults::AUTO_SHRINK;
    bool enableLP = OptimizerHelpers::Defaults::ENABLE_LP;
    bool autoManagePylons = OptimizerHelpers::Defaults::AUTO_MANAGE_PYLONS;

    char filename[128] = "layout.json";

    // --- GUI Layout Tracking ---
    Rectangle panelRect = {0, 0, 0, 0};

    // --- Drag and Drop State ---
    bool requestAddFacility = false;
    std::string dragFacilityId;
    Vector2 dropPos = {0, 0};

    // --- IO Line Config (Valley IV) ---
    IOLineConfig ioLineConfig;
    bool ioLineConfigChanged = false;

    /** @brief Renders the floating ImGui interface with control widgets. */
    void render(const CompactorSA& sa, const CompactorMT& mt, const FixedOutlineGrid& grid,
                const std::vector<FacilityNode>& nodes, const std::vector<LogicNet>& nets,
                const std::vector<RoutedNet>& routedNets,
                bool parallelRunning = false);
};
