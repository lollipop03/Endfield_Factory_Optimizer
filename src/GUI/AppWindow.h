#pragma once
#include "raylib.h"
#include "../Core/FacilityNode.h"
#include "../Core/LogicNet.h"
#include "../Optimizer/FixedOutlineGrid.h"
#include "../Optimizer/Router.h"
#include <vector>

/** @brief Main application window manager and Raylib/Input handler. */
class AppWindow {
public:
    static constexpr int SCREEN_W = 1280;
    static constexpr int SCREEN_H = 720;
    static constexpr float CELL_SIZE = 20.0f; // pixels per grid cell

    Camera2D camera = {};

    /** @brief Initializes Raylib window, camera, and FPS settings. */
    void init();
    /** @brief Closes the window and cleans up resources. */
    void shutdown();
    bool shouldClose() const;

    void beginFrame();
    void endFrame();

    /** @brief Handles mouse interaction (panning, zooming, dragging nodes). */
    void handleInteraction(std::vector<FacilityNode>& nodes);

    // Drag and drop state
    int draggedNodeIdx = -1;
    Vector2 dragOffset = {0, 0};

    // Interaction state
    int releasedNodeIdx = -1;

    // Connection state
    int connectingSrcNodeIdx = -1;
    int connectingSrcPortIdx = -1;
    bool connectingSrcIsOutput = false;

    struct ConnectRequest {
        int srcNodeIdx = -1;
        int srcPortIdx = -1;
        int dstNodeIdx = -1;
        int dstPortIdx = -1;
        bool active() const { return srcNodeIdx != -1 && dstNodeIdx != -1; }
        void clear() { srcNodeIdx = -1; srcPortIdx = -1; dstNodeIdx = -1; dstPortIdx = -1; }
    } reqConnect;

    struct DeleteRequest {
        int nodeIdx = -1;
        int portIdx = -1;
        bool isOutput = false;
        bool active() const { return nodeIdx != -1; }
        void clear() { nodeIdx = -1; portIdx = -1; }
    } reqDelete;

    // Drawing
    /** @brief Renders the background grid and bounding box. */
    void drawGrid(const FixedOutlineGrid& grid);
    /** @brief Renders all facilities as colored AABBs. */
    void drawFacilities(const std::vector<FacilityNode>& nodes);
    /** @brief Renders a preview outline snapping to the grid when dragging a facility from the UI. */
    void drawDragPreview(const std::string& typeId);
    /** @brief Renders the logical 'as-the-crow-flies' connection lines. */
    void drawConnections(const std::vector<FacilityNode>& nodes, const std::vector<LogicNet>& nets);
    /** @brief Renders the actual A* orthogonal belt paths. */
    void drawRoutes(const std::vector<RoutedNet>& routedNets);

private:
    Color getFacilityColor(const std::string& typeId) const;
    Vector2 gridToScreen(float gx, float gy) const;
};
