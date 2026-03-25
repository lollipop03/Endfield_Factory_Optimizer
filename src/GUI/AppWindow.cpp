/** @file AppWindow.cpp - Raylib window management and 2D rendering logic. */
#include "AppWindow.h"
#include "../Core/GameData.h"
#include "imgui.h"
#include <unordered_map>
#include <cmath>

static int hitPort(const FacilityNode& n, float gx, float gy, bool isOutput) {
    auto ports = isOutput ? n.getWorldOutputs() : n.getWorldInputs();
    for (size_t i = 0; i < ports.size(); ++i) {
        float cx = ports[i].x + 0.5f + ports[i].dx * 0.5f;
        float cy = ports[i].y + (isOutput ? 0.0f : 1.0f) + ports[i].dy * 0.5f;
        if ((gx - cx) * (gx - cx) + (gy - cy) * (gy - cy) < 0.35f * 0.35f) {
            return (int)i;
        }
    }
    return -1;
}

void AppWindow::init() {
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT);
    InitWindow(SCREEN_W, SCREEN_H, "Endfield Factory Optimizer");
    SetTargetFPS(60);

    camera.target = {0.0f, 0.0f};
    camera.offset = {SCREEN_W / 2.0f, SCREEN_H / 2.0f};
    camera.rotation = 0.0f;
    camera.zoom = 1.0f;
}

void AppWindow::shutdown() {
    CloseWindow();
}

bool AppWindow::shouldClose() const {
    return WindowShouldClose();
}

void AppWindow::beginFrame() {
    BeginDrawing();
    ClearBackground({25, 25, 30, 255}); // dark background
}

void AppWindow::endFrame() {
    EndDrawing();
}

void AppWindow::handleInteraction(std::vector<FacilityNode>& nodes) {
    releasedNodeId = -1;
    requestConnectSrc = -1;
    requestConnectDst = -1;

    if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) {
        if (connectingSrcNodeId != -1) {
            connectingSrcNodeId = -1;
            connectingSrcPortIdx = -1;
        } else {
            Vector2 mouseWorldPos = GetScreenToWorld2D(GetMousePosition(), camera);
            float gx = mouseWorldPos.x / CELL_SIZE;
            float gy = mouseWorldPos.y / CELL_SIZE;

            for (int i = (int)nodes.size() - 1; i >= 0; i--) {
                const auto& n = nodes[i];
                int outIdx = hitPort(n, gx, gy, true);
                if (outIdx != -1) {
                    requestDeletePortConnsNodeId = i;
                    requestDeletePortConnsPortIdx = outIdx;
                    requestDeletePortIsOutput = true;
                    break;
                }
                int inIdx = hitPort(n, gx, gy, false);
                if (inIdx != -1) {
                    requestDeletePortConnsNodeId = i;
                    requestDeletePortConnsPortIdx = inIdx;
                    requestDeletePortIsOutput = false;
                    break;
                }
            }
        }
    }

    if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {
        releasedNodeId = draggedNodeId;
        draggedNodeId = -1;

        if (connectingSrcNodeId != -1) {
            Vector2 mouseWorldPos = GetScreenToWorld2D(GetMousePosition(), camera);
            float gx = mouseWorldPos.x / CELL_SIZE;
            float gy = mouseWorldPos.y / CELL_SIZE;

            int dstNodeId = -1;
            int dstPortIdx = -1;
            for (int i = (int)nodes.size() - 1; i >= 0; i--) {
                const auto& n = nodes[i];
                int inPortIdx = hitPort(n, gx, gy, false);
                if (inPortIdx != -1) {
                    dstNodeId = i;
                    dstPortIdx = inPortIdx;
                    break;
                }
            }

            if (dstNodeId != -1 && dstNodeId != connectingSrcNodeId) {
                requestConnectSrc = connectingSrcNodeId;
                requestConnectDst = dstNodeId;
                requestConnectSrcPort = connectingSrcPortIdx;
                requestConnectDstPort = dstPortIdx;
            }
            connectingSrcNodeId = -1;
            connectingSrcPortIdx = -1;
        }
    }

    if (ImGui::GetIO().WantCaptureMouse && draggedNodeId == -1 && connectingSrcNodeId == -1) return;

    // Zoom with scroll wheel
    float wheel = GetMouseWheelMove();
    if (wheel != 0) {
        // Zoom toward mouse position
        Vector2 mouseWorldPos = GetScreenToWorld2D(GetMousePosition(), camera);
        camera.zoom += wheel * 0.1f * camera.zoom;
        if (camera.zoom < 0.1f) camera.zoom = 0.1f;
        if (camera.zoom > 10.0f) camera.zoom = 10.0f;
        // Adjust offset to zoom toward mouse
        Vector2 mouseWorldPosAfter = GetScreenToWorld2D(GetMousePosition(), camera);
        camera.target.x += mouseWorldPos.x - mouseWorldPosAfter.x;
        camera.target.y += mouseWorldPos.y - mouseWorldPosAfter.y;
    }

    // Standard Pan with middle/right mouse button
    if (IsMouseButtonDown(MOUSE_BUTTON_MIDDLE) || IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) {
        Vector2 delta = GetMouseDelta();
        camera.target.x -= delta.x / camera.zoom;
        camera.target.y -= delta.y / camera.zoom;
    }

    // Left-click Interaction: Dragging nodes or Background Panning
    Vector2 mouseWorldPos = GetScreenToWorld2D(GetMousePosition(), camera);
    float gx = mouseWorldPos.x / CELL_SIZE;
    float gy = mouseWorldPos.y / CELL_SIZE;

    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        // Find if a node was clicked
        draggedNodeId = -1;
        connectingSrcNodeId = -1;
        connectingSrcPortIdx = -1;
        int clickedNodeId = -1;
        int clickedOutPortIdx = -1;
        for (int i = (int)nodes.size() - 1; i >= 0; i--) { // Reverse order for top-most selection
            const auto& n = nodes[i];
            
            // Check port hit first
            int outPortIdx = hitPort(n, gx, gy, true); // true = Output ports
            if (outPortIdx != -1) {
                clickedNodeId = i;
                clickedOutPortIdx = outPortIdx;
                break;
            }

            if (gx >= n.x && gx <= n.x + n.getW() &&
                gy >= n.y && gy <= n.y + n.getH()) {
                clickedNodeId = i;
                dragOffset = {gx - n.x, gy - n.y};
                break;
            }
        }
        if (clickedNodeId != -1) {
            if (clickedOutPortIdx != -1) {
                connectingSrcNodeId = clickedNodeId;
                connectingSrcPortIdx = clickedOutPortIdx;
            } else {
                draggedNodeId = clickedNodeId;
            }
        }
    }

    if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
        if (draggedNodeId != -1) {
            // Drag node with grid snapping
            nodes[draggedNodeId].x = (int)round(gx - dragOffset.x);
            nodes[draggedNodeId].y = (int)round(gy - dragOffset.y);
        } else if (connectingSrcNodeId == -1) {
            // Background Panning (Map-like)
            Vector2 delta = GetMouseDelta();
            camera.target.x -= delta.x / camera.zoom;
            camera.target.y -= delta.y / camera.zoom;
        }
    }
}

Vector2 AppWindow::gridToScreen(float gx, float gy) const {
    return {gx * CELL_SIZE, gy * CELL_SIZE};
}

void AppWindow::drawGrid(const FixedOutlineGrid& grid) {
    // Draw subtle grid lines
    Color gridLineColor = {50, 50, 60, 100};
    for (int x = 0; x <= grid.width; x++) {
        Vector2 start = gridToScreen((float)x, 0);
        Vector2 end = gridToScreen((float)x, (float)grid.height);
        DrawLineV(start, end, gridLineColor);
    }
    for (int y = 0; y <= grid.height; y++) {
        Vector2 start = gridToScreen(0, (float)y);
        Vector2 end = gridToScreen((float)grid.width, (float)y);
        DrawLineV(start, end, gridLineColor);
    }

    // Draw bounding box outline (thick)
    Vector2 tl = gridToScreen(0, 0);
    Vector2 br = gridToScreen((float)grid.width, (float)grid.height);
    DrawRectangleLinesEx({tl.x, tl.y, br.x - tl.x, br.y - tl.y}, 2.0f, {80, 160, 255, 200});
}

void AppWindow::drawFacilities(const std::vector<FacilityNode>& nodes) {
    for (const auto& n : nodes) {
        Vector2 pos = gridToScreen((float)n.x, (float)n.y);
        float w = n.getW() * CELL_SIZE;
        float h = n.getH() * CELL_SIZE;

        Color col = getFacilityColor(n.typeId);

        // Filled rectangle with slight transparency
        Color fillCol = col;
        fillCol.a = 180;
        DrawRectangleV(pos, {w, h}, fillCol);

        // Border
        DrawRectangleLinesEx({pos.x, pos.y, w, h}, 1.5f, col);

        // Name label
        const auto* ft = GameData::instance().getFacilityType(n.typeId);
        const char* label = ft ? ft->displayName.c_str() : n.typeId.c_str();
        int fontSize = 10;
        int textW = MeasureText(label, fontSize);
        DrawText(label, (int)(pos.x + w/2.0f - textW/2.0f), (int)(pos.y + h/2.0f - fontSize/2.0f), fontSize, WHITE);

        // Draw ports
        Vector2 mouseWorldPos = GetScreenToWorld2D(GetMousePosition(), camera);
        float gx = mouseWorldPos.x / CELL_SIZE;
        float gy = mouseWorldPos.y / CELL_SIZE;

        auto inPorts = n.getWorldInputs();
        for (size_t i = 0; i < inPorts.size(); ++i) {
            const auto& p = inPorts[i];
            Vector2 tl = gridToScreen(p.x + 0.5f + p.dx * 0.5f - 0.5f, p.y + 0.5f + p.dy * 0.5f);
            bool hovered = ((float)i == (float)hitPort(n, gx, gy, false));
            Color col = {80, 220, 80, (unsigned char)(hovered ? 200 : 100)};
            DrawRectangleV(tl, {CELL_SIZE, CELL_SIZE}, col);
            DrawRectangleLinesEx({tl.x, tl.y, CELL_SIZE, CELL_SIZE}, 1.0f, {50, 200, 50, 180});
        }

        auto outPorts = n.getWorldOutputs();
        for (size_t i = 0; i < outPorts.size(); ++i) {
            const auto& p = outPorts[i];
            Vector2 tl = gridToScreen(p.x + 0.5f + p.dx * 0.5f - 0.5f, p.y + 0.5f + p.dy * 0.5f - 1.0f);
            bool hovered = ((float)i == (float)hitPort(n, gx, gy, true));
            Color col = {220, 80, 80, (unsigned char)(hovered ? 200 : 100)};
            DrawRectangleV(tl, {CELL_SIZE, CELL_SIZE}, col);
            DrawRectangleLinesEx({tl.x, tl.y, CELL_SIZE, CELL_SIZE}, 1.0f, {200, 50, 50, 180});
        }
    }
}

void AppWindow::drawConnections(const std::vector<FacilityNode>& nodes, const std::vector<LogicNet>& nets) {
    for (const auto& net : nets) {
        const FacilityNode* a = nullptr;
        const FacilityNode* b = nullptr;
        for (const auto& n : nodes) {
            if (n.id == net.srcId) a = &n;
            if (n.id == net.dstId) b = &n;
        }
        if (!a || !b) continue;

        Vector2 start = gridToScreen(a->centerX(), a->centerY());
        Vector2 end = gridToScreen(b->centerX(), b->centerY());

        DrawLineEx(start, end, 1.0f, {255, 255, 100, 60});
    }

    if (connectingSrcNodeId != -1 && connectingSrcNodeId < (int)nodes.size()) {
        const auto& srcNode = nodes[connectingSrcNodeId];
        Vector2 start = gridToScreen(srcNode.centerX(), srcNode.centerY());
        if (connectingSrcPortIdx != -1) {
            auto outPorts = srcNode.getWorldOutputs();
            if (connectingSrcPortIdx < (int)outPorts.size()) {
                const auto& p = outPorts[connectingSrcPortIdx];
                start = gridToScreen(p.x + 0.5f + p.dx * 0.5f, p.y + p.dy * 0.5f);
            }
        }
        Vector2 end = GetScreenToWorld2D(GetMousePosition(), camera);
        DrawLineEx(start, end, 2.0f, {100, 200, 255, 180});
    }
}

void AppWindow::drawRoutes(const std::vector<RoutedNet>& routedNets) {
    for (const auto& rNet : routedNets) {
        if (!rNet.success || rNet.path.size() < 2) continue;
        
        for (size_t i = 0; i < rNet.path.size() - 1; i++) {
            Vector2 p1 = gridToScreen(rNet.path[i].x + 0.5f, rNet.path[i].y + 0.5f);
            Vector2 p2 = gridToScreen(rNet.path[i+1].x + 0.5f, rNet.path[i+1].y + 0.5f);
            DrawLineEx(p1, p2, 4.0f, {0, 255, 120, 200}); // Belt line
            DrawCircleV(p1, 2.5f, {0, 200, 100, 255});    // Joint
        }
        Vector2 pend = gridToScreen(rNet.path.back().x + 0.5f, rNet.path.back().y + 0.5f);
        DrawCircleV(pend, 2.5f, {0, 200, 100, 255});
    }
}

void AppWindow::drawDragPreview(const std::string& typeId) {
    const auto* ft = GameData::instance().getFacilityType(typeId);
    if (!ft) return;
    Vector2 worldPos = GetScreenToWorld2D(GetMousePosition(), camera);
    int gx = (int)round(worldPos.x / CELL_SIZE);
    int gy = (int)round(worldPos.y / CELL_SIZE);
    
    Vector2 pos = gridToScreen((float)gx, (float)gy);
    float w = ft->gridW * CELL_SIZE;
    float h = ft->gridH * CELL_SIZE;
    Color col = getFacilityColor(typeId);
    Color fillCol = col;
    fillCol.a = 60; // Increased opacity to match actual placed node
    DrawRectangleV(pos, {w, h}, fillCol);
    DrawRectangleLinesEx({pos.x, pos.y, w, h}, 2.5f, col); // Colored border instead of white
}

Color AppWindow::getFacilityColor(const std::string& typeId) const {
    // Map facility types to distinct colors via HSV hue
    static const std::unordered_map<std::string, Color> colorMap = {
        {"ITEM_PORT_FURNANCE_1",        {255, 100, 50, 255}},   // orange-red
        {"ITEM_PORT_GRINDER_1",        {100, 200, 100, 255}},   // green
        {"ITEM_PORT_SHAPER_1",         {100, 150, 255, 255}},   // blue
        {"ITEM_PORT_WINDER_1",         {200, 100, 255, 255}},   // purple
        {"ITEM_PORT_CMPT_MC_1",   {255, 200, 50, 255}},    // gold
        {"ITEM_PORT_SEEDCOL_1", {50, 200, 50, 255}},     // bright green
        {"ITEM_PORT_PLANTER_1",        {100, 255, 150, 255}},   // mint
        {"ITEM_PORT_FILLING_PD_MC_1",  {255, 150, 200, 255}},   // pink
        {"ITEM_PORT_TOOLS_ASM_MC_1",   {200, 200, 100, 255}},   // yellow-green
        {"ITEM_PORT_DISMANTLER_1",     {255, 80, 80, 255}},     // red
        {"ITEM_PORT_LIQUID_CLEANER_1", {80, 200, 255, 255}},    // cyan
        {"ITEM_PORT_MIX_POOL_1",       {150, 100, 200, 255}},   // lavender
        {"ITEM_PORT_THICKENER_1",      {200, 150, 100, 255}},   // tan
        {"ITEM_PORT_XIRANITE_OVEN_1",  {255, 50, 150, 255}},    // magenta
    };

    auto it = colorMap.find(typeId);
    if (it != colorMap.end()) return it->second;
    return {180, 180, 180, 255}; // gray fallback
}
