#pragma once
#include "../Core/FacilityNode.h"
#include "../Core/LogicNet.h"
#include "../Optimizer/FixedOutlineGrid.h"
#include "../Optimizer/CompactorSA.h"
#include <vector>

/** @brief ImGui control panel for adjusting optimizer parameters and triggering actions. */
class ImGuiLayer {
public:
    // SA parameters (exposed for sliders)
    float initialTemp = 1000.0f;
    float coolingRate = 0.9995f;
    float alpha = 1.0f;
    float beta = 100.0f;
    float gamma = 50.0f;
    float delta = 30.0f;
    float epsilon = 500.0f;
    int stepsPerFrame = 500;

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
    bool autoShrink = false;
    bool preOptimize = true;
    bool enableLP = true;

    char filename[128] = "layout.json";

    /** @brief Renders the floating ImGui interface with control widgets. */
    void render(const CompactorSA& sa, const FixedOutlineGrid& grid,
                const std::vector<FacilityNode>& nodes, const std::vector<LogicNet>& nets);
};
