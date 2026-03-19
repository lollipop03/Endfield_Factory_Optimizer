#pragma once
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
    float initialTemp = 1000.0f;
    float coolingRate = 0.9995f;
    float alpha = 2.0f;
    float beta = 100.0f;
    float gamma = 50.0f;
    float delta = 30.0f;
    float epsilon = 500.0f;
    float zeta = 10.0f;
    float eta = 20.0f;
    int stepsPerFrame = 50;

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

    /** @brief Renders the floating ImGui interface with control widgets. */
    void render(const CompactorSA& sa, const FixedOutlineGrid& grid,
                const std::vector<FacilityNode>& nodes, const std::vector<LogicNet>& nets,
                const std::vector<RoutedNet>& routedNets);
};
