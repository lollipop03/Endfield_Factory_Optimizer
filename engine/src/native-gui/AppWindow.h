/**
 * @file AppWindow.h
 * @brief Native Raylib window manager, camera controls, canvas rendering, and pointer input.
 */
#pragma once
#include "raylib.h"
#include "core/FacilityNode.h"
#include "core/LogicNet.h"
#include "core/IOLineConfig.h"
#include "optimizer/FixedOutlineGrid.h"
#include "optimizer/Router.h"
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

    /** @brief Results of user interaction in a single frame. */
    struct InteractionResult {
        bool nodeMoved = false;   // True if a node was dragged this frame
        bool nodeDropped = false; // True if a node was released this frame
        bool nodeDeleted = false; // True if node was dropped over UI (delete request)
        int targetNodeIdx = -1;   // The index of the node involved
        int targetNodeId = -1;    // The stable ID of the node involved
    };

    /** @brief Handles mouse interaction (panning, zooming, dragging nodes). */
    InteractionResult handleInteraction(std::vector<FacilityNode>& nodes, Rectangle guiRect);

    struct InteractionState {
        int draggedNodeIdx = -1;
        Vector2 dragOffset = {0, 0};
        int releasedNodeIdx = -1;

        int connectingSrcNodeIdx = -1;
        int connectingSrcPortIdx = -1;
        bool connectingSrcIsOutput = false;
        TransportKind connectingSrcKind = TransportKind::Conveyor;

        void clearDrag() { draggedNodeIdx = -1; dragOffset = {0, 0}; }
        void clearConnect() {
            connectingSrcNodeIdx = -1;
            connectingSrcPortIdx = -1;
            connectingSrcIsOutput = false;
            connectingSrcKind = TransportKind::Conveyor;
        }
    } interact;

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

    struct RotateRequest {
        int nodeIdx = -1;
        bool active() const { return nodeIdx != -1; }
        void clear() { nodeIdx = -1; }
    } reqRotate;

    // Drawing
    /** @brief Renders the background grid and bounding box. */
    void drawGrid(const FixedOutlineGrid& grid);
    /** @brief Renders all facilities as colored AABBs. */
    void drawFacilities(const std::vector<FacilityNode>& nodes);
    /** @brief Renders a preview outline snapping to the grid when dragging a facility from the UI. */
    void drawDragPreview(const std::string& typeId);
    /** @brief Renders the logical 'as-the-crow-flies' connection lines. */
    void drawConnections(const std::vector<FacilityNode>& nodes, const std::vector<LogicNet>& nets, const std::vector<RoutedNet>& routedNets);
    /** @brief Renders the actual A* orthogonal belt paths. */
    void drawRoutes(const std::vector<RoutedNet>& routedNets);
    /** @brief Renders Valley IV IO lines on the north and west grid edges. */
    void drawIOLines(const IOLineConfig& cfg, const FixedOutlineGrid& grid);

private:
    Color getFacilityColor(const std::string& typeId) const;
    Vector2 gridToScreen(float gx, float gy) const;

    void handleRightClick(const std::vector<FacilityNode>& nodes, float gx, float gy);
    void handleLeftClickReleased(const std::vector<FacilityNode>& nodes, float gx, float gy);
    void handleLeftClickPressed(const std::vector<FacilityNode>& nodes, float gx, float gy);
    void handleLeftClickDown(std::vector<FacilityNode>& nodes, float gx, float gy);
    void handleCameraControls();
};
