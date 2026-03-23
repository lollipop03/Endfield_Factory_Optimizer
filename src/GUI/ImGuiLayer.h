#pragma once
#include "raylib.h"
#include "../Core/FacilityNode.h"
#include "../Core/LogicNet.h"
#include "../Optimizer/FixedOutlineGrid.h"
#include "../Optimizer/CompactorSA.h"
#include "../Optimizer/Router.h"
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

    // Mock generator
    int nodeCount = 15;

    // Actions requested by user
    bool requestGenerate = false;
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
    bool preOptimize = true;
    bool enableLP = false;

    char filename[128] = "layout.json";

    // --- Drag and Drop State ---
    bool requestAddFacility = false;
    std::string dragFacilityId;
    Vector2 dropPos = {0, 0};

    /** @brief Renders the floating ImGui interface with control widgets. */
    void render(const CompactorSA& sa, const FixedOutlineGrid& grid,
                const std::vector<FacilityNode>& nodes, const std::vector<LogicNet>& nets,
                const std::vector<RoutedNet>& routedNets);
};
