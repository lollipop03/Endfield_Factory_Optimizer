#pragma once
#include "raylib.h"
#include "../Core/FacilityNode.h"
#include "../Core/LogicNet.h"
#include "../Optimizer/FixedOutlineGrid.h"
#include "../Optimizer/Router.h"
#include <vector>

class AppWindow {
public:
    static constexpr int SCREEN_W = 1280;
    static constexpr int SCREEN_H = 720;
    static constexpr float CELL_SIZE = 20.0f; // pixels per grid cell

    Camera2D camera = {};

    void init();
    void shutdown();
    bool shouldClose() const;

    void beginFrame();
    void endFrame();

    void handleInteraction(std::vector<FacilityNode>& nodes);

    // Interaction state
    int draggedNodeId = -1;
    Vector2 dragOffset = {0, 0};

    // Drawing
    void drawGrid(const FixedOutlineGrid& grid);
    void drawFacilities(const std::vector<FacilityNode>& nodes);
    void drawConnections(const std::vector<FacilityNode>& nodes, const std::vector<LogicNet>& nets);
    void drawRoutes(const std::vector<RoutedNet>& routedNets);

private:
    Color getFacilityColor(const std::string& typeId) const;
    Vector2 gridToScreen(float gx, float gy) const;
};
