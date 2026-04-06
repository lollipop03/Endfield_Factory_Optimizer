#pragma once
#include "raylib.h"
#include "../Core/FacilityNode.h"
#include "../Core/LogicNet.h"
#include "../Core/IOLineConfig.h"
#include "../Optimizer/FixedOutlineGrid.h"
#include "../Optimizer/CompactorSA.h"
#include "../Optimizer/Router.h"
#include "../Optimizer/CompactorMT.h"
#include <vector>

/** @brief ImGui control panel for adjusting optimizer parameters and triggering actions. */
class ImGuiLayer {
public:
    // SA parameters (exposed for sliders)
    CompactorSA::SAConfig saConfig;
    int stepsPerFrame = 50;
    int threadCount = 4;
    bool requestParallel = false;

    // Grid parameters
    int gridWidth = 30;
    int gridHeight = 30;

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
    bool autoShrink = true;
    bool enableLP = false;

    char filename[128] = "layout.json";

    // --- GUI Layout Tracking ---
    Rectangle panelRect = {0, 0, 0, 0};

    // --- Drag and Drop State ---
    bool requestAddFacility = false;
    std::string dragFacilityId;
    Vector2 dropPos = {0, 0};

    // --- IO Line Config (Vally IV) ---
    IOLineConfig ioLineConfig;
    bool ioLineConfigChanged = false;

    /** @brief Renders the floating ImGui interface with control widgets. */
    void render(const CompactorSA& sa, const CompactorMT& mt, const FixedOutlineGrid& grid,
                const std::vector<FacilityNode>& nodes, const std::vector<LogicNet>& nets,
                const std::vector<RoutedNet>& routedNets);
};
