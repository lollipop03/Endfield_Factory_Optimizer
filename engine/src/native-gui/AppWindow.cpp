/** @file AppWindow.cpp - Raylib window management and 2D rendering logic. */
#include "native-gui/AppWindow.h"
#include "core/GameData.h"
#include "imgui.h"
#include <unordered_map>
#include <cmath>
#include <algorithm>

static bool useCompactLogisticsPortGui(const FacilityNode& n) {
    return isLogisticsJunctionType(n.typeId) && n.getW() == 1 && n.getH() == 1;
}

static float getPortGuiSizeCells(const FacilityNode& n) {
    return useCompactLogisticsPortGui(n) ? (1.0f / 3.0f) : 1.0f;
}

static float getPortHitRadiusCells(const FacilityNode& n) {
    return useCompactLogisticsPortGui(n) ? 0.22f : 0.45f;
}

static Vector2 getPortCenter(const FacilityNode& n, const Port& p) {
    float cx = p.x + 0.5f;
    float cy = p.y + 0.5f;
    if (useCompactLogisticsPortGui(n)) {
        // For 1x1 logistics junctions, push GUI ports toward their facing side.
        constexpr float kOffsetToEdge = 1.0f / 3.0f;
        cx += p.dx * kOffsetToEdge;
        cy += p.dy * kOffsetToEdge;
    }
    return {cx, cy};
}

static int hitPort(const FacilityNode& n, float gx, float gy, bool isOutput,
                   const TransportKind* requiredKind = nullptr) {
    auto ports = isOutput ? n.getWorldOutputs() : n.getWorldInputs();
    const float hitRadius = getPortHitRadiusCells(n);
    for (size_t i = 0; i < ports.size(); ++i) {
        if (requiredKind && ports[i].kind != *requiredKind) continue;
        Vector2 c = getPortCenter(n, ports[i]);
        if ((gx - c.x) * (gx - c.x) + (gy - c.y) * (gy - c.y) < hitRadius * hitRadius) {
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

AppWindow::InteractionResult AppWindow::handleInteraction(std::vector<FacilityNode>& nodes, Rectangle guiRect) {
    InteractionResult res;
    interact.releasedNodeIdx = -1;
    reqConnect.clear();
    reqDelete.clear();
    reqRotate.clear();

    Vector2 mouseWorldPos = GetScreenToWorld2D(GetMousePosition(), camera);
    float gx = mouseWorldPos.x / CELL_SIZE;
    float gy = mouseWorldPos.y / CELL_SIZE;

    int draggedIdx = interact.draggedNodeIdx;
    int oldX = -1, oldY = -1;
    if (draggedIdx != -1 && draggedIdx < (int)nodes.size()) {
        oldX = nodes[draggedIdx].x;
        oldY = nodes[draggedIdx].y;
    }

    if (ImGui::GetIO().WantCaptureMouse && interact.draggedNodeIdx == -1 && interact.connectingSrcNodeIdx == -1) return res;

    handleCameraControls();

    if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) {
        handleRightClick(nodes, gx, gy);
    }

    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        handleLeftClickPressed(nodes, gx, gy);
    }

    if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
        handleLeftClickDown(nodes, gx, gy);
    }

    if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {
        handleLeftClickReleased(nodes, gx, gy);
    }

    // Check if node moved during this frame
    if (draggedIdx != -1 && draggedIdx < (int)nodes.size()) {
        if (nodes[draggedIdx].x != oldX || nodes[draggedIdx].y != oldY) {
            res.nodeMoved = true;
            res.targetNodeIdx = draggedIdx;
            res.targetNodeId = nodes[draggedIdx].id;
        }
    }

    // Check if node was released this frame
    if (interact.releasedNodeIdx != -1 && interact.releasedNodeIdx < (int)nodes.size()) {
        res.nodeDropped = true;
        res.targetNodeIdx = interact.releasedNodeIdx;
        res.targetNodeId = nodes[interact.releasedNodeIdx].id;
        
        // Check if dropped on UI (using tracked guiRect)
        Vector2 mousePos = GetMousePosition();
        if (ImGui::GetIO().WantCaptureMouse || CheckCollisionPointRec(mousePos, guiRect)) {
            res.nodeDeleted = true;
        }
    }

    return res;
}

void AppWindow::handleRightClick(const std::vector<FacilityNode>& nodes, float gx, float gy) {
    if (interact.connectingSrcNodeIdx != -1) {
        interact.clearConnect();
    } else {
        for (int i = (int)nodes.size() - 1; i >= 0; i--) {
            const auto& n = nodes[i];
            int outIdx = hitPort(n, gx, gy, true);
            if (outIdx != -1) {
                reqDelete.nodeIdx = i;
                reqDelete.portIdx = outIdx;
                reqDelete.isOutput = true;
                break;
            }
            int inIdx = hitPort(n, gx, gy, false);
            if (inIdx != -1) {
                reqDelete.nodeIdx = i;
                reqDelete.portIdx = inIdx;
                reqDelete.isOutput = false;
                break;
            }
            if (gx >= n.x && gx <= n.x + n.getW() &&
                gy >= n.y && gy <= n.y + n.getH()) {
                reqRotate.nodeIdx = i;
                break;
            }
        }
    }
}

void AppWindow::handleLeftClickReleased(const std::vector<FacilityNode>& nodes, float gx, float gy) {
    interact.releasedNodeIdx = interact.draggedNodeIdx;
    interact.draggedNodeIdx = -1;

    if (interact.connectingSrcNodeIdx != -1) {
        int dstNodeIdx = -1;
        int dstPortIdx = -1;
        for (int i = (int)nodes.size() - 1; i >= 0; i--) {
            const auto& n = nodes[i];
            int portHit = hitPort(n, gx, gy, !interact.connectingSrcIsOutput, &interact.connectingSrcKind);
            if (portHit != -1) {
                dstNodeIdx = i;
                dstPortIdx = portHit;
                break;
            }
        }

        if (dstNodeIdx != -1 && dstNodeIdx != interact.connectingSrcNodeIdx) {
            if (interact.connectingSrcIsOutput) {
                reqConnect.srcNodeIdx = interact.connectingSrcNodeIdx;
                reqConnect.dstNodeIdx = dstNodeIdx;
                reqConnect.srcPortIdx = interact.connectingSrcPortIdx;
                reqConnect.dstPortIdx = dstPortIdx;
            } else {
                reqConnect.srcNodeIdx = dstNodeIdx;
                reqConnect.dstNodeIdx = interact.connectingSrcNodeIdx;
                reqConnect.srcPortIdx = dstPortIdx;
                reqConnect.dstPortIdx = interact.connectingSrcPortIdx;
            }
        }
        interact.clearConnect();
    }
}

void AppWindow::handleLeftClickPressed(const std::vector<FacilityNode>& nodes, float gx, float gy) {
    interact.clearDrag();
    interact.clearConnect();
    int clickedNodeIdx = -1;
    int clickedPortIdx = -1;
    bool isOut = false;
    
    for (int i = (int)nodes.size() - 1; i >= 0; i--) { 
        const auto& n = nodes[i];
        
        int outPortIdx = hitPort(n, gx, gy, true); 
        if (outPortIdx != -1) {
            clickedNodeIdx = i;
            clickedPortIdx = outPortIdx;
            isOut = true;
            break;
        }

        int inPortIdx = hitPort(n, gx, gy, false);
        if (inPortIdx != -1) {
            clickedNodeIdx = i;
            clickedPortIdx = inPortIdx;
            isOut = false;
            break;
        }

        if (gx >= n.x && gx <= n.x + n.getW() &&
            gy >= n.y && gy <= n.y + n.getH()) {
            clickedNodeIdx = i;
            interact.dragOffset = {gx - n.x, gy - n.y};
            break;
        }
    }
    if (clickedNodeIdx != -1) {
        if (clickedPortIdx != -1) {
            interact.connectingSrcNodeIdx = clickedNodeIdx;
            interact.connectingSrcPortIdx = clickedPortIdx;
            interact.connectingSrcIsOutput = isOut;
            const auto ports = isOut ? nodes[clickedNodeIdx].getWorldOutputs()
                                     : nodes[clickedNodeIdx].getWorldInputs();
            interact.connectingSrcKind = (clickedPortIdx < (int)ports.size())
                ? ports[clickedPortIdx].kind
                : TransportKind::Conveyor;
        } else {
            interact.draggedNodeIdx = clickedNodeIdx;
        }
    }
}

void AppWindow::handleLeftClickDown(std::vector<FacilityNode>& nodes, float gx, float gy) {
    if (interact.draggedNodeIdx != -1) {
        nodes[interact.draggedNodeIdx].x = (int)round(gx - interact.dragOffset.x);
        nodes[interact.draggedNodeIdx].y = (int)round(gy - interact.dragOffset.y);
        nodes[interact.draggedNodeIdx].invalidatePortCache();
    } else if (interact.connectingSrcNodeIdx == -1) {
        Vector2 delta = GetMouseDelta();
        camera.target.x -= delta.x / camera.zoom;
        camera.target.y -= delta.y / camera.zoom;
    }
}

void AppWindow::handleCameraControls() {
    float wheel = GetMouseWheelMove();
    if (wheel != 0) {
        Vector2 mouseWorldPos = GetScreenToWorld2D(GetMousePosition(), camera);
        camera.zoom += wheel * 0.1f * camera.zoom;
        if (camera.zoom < 0.1f) camera.zoom = 0.1f;
        if (camera.zoom > 10.0f) camera.zoom = 10.0f;
        Vector2 mouseWorldPosAfter = GetScreenToWorld2D(GetMousePosition(), camera);
        camera.target.x += mouseWorldPos.x - mouseWorldPosAfter.x;
        camera.target.y += mouseWorldPos.y - mouseWorldPosAfter.y;
    }
    
    if (IsMouseButtonDown(MOUSE_BUTTON_MIDDLE) || IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) {
        Vector2 delta = GetMouseDelta();
        camera.target.x -= delta.x / camera.zoom;
        camera.target.y -= delta.y / camera.zoom;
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
    Vector2 mouseWorldPos = GetScreenToWorld2D(GetMousePosition(), camera);
    float gx = mouseWorldPos.x / CELL_SIZE;
    float gy = mouseWorldPos.y / CELL_SIZE;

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

        // Draw Pylon supply range (12x12 blue boundary) for Electric & Xiranite Pylons
        const int reach = (ft && ft->powerSupplyReach > 0)
            ? ft->powerSupplyReach
            : (isPowerPylonType(n.typeId) ? static_cast<int>(PYLON_RANGE) - 1 : 0);
        if (reach > 0) {
            Vector2 rangeTL = gridToScreen((float)(n.x - reach), (float)(n.y - reach));
            Vector2 rangeBR = gridToScreen((float)(n.x + n.getW() + reach), (float)(n.y + n.getH() + reach));

            Color blueRange = {80, 160, 255, 40}; // subtle blue fill
            DrawRectangleV(rangeTL, {rangeBR.x - rangeTL.x, rangeBR.y - rangeTL.y}, blueRange);
            DrawRectangleLinesEx({rangeTL.x, rangeTL.y, rangeBR.x - rangeTL.x, rangeBR.y - rangeTL.y}, 2.0f, {100, 200, 255, 150});
        }

        const float portSizeCells = getPortGuiSizeCells(n);
        const float portSizePx = CELL_SIZE * portSizeCells;

        auto inPorts = n.getWorldInputs();
        const int hoveredInputIdx = hitPort(n, gx, gy, false);
        for (size_t i = 0; i < inPorts.size(); ++i) {
            const auto& p = inPorts[i];
            bool hovered = ((int)i == hoveredInputIdx);
            Vector2 c = getPortCenter(n, p);
            if (p.kind == TransportKind::Pipe) {
                Vector2 centerPx = gridToScreen(c.x, c.y);
                float radius = portSizePx * 0.42f;
                DrawCircleV(centerPx, radius, {34, 211, 238, (unsigned char)(hovered ? 215 : 120)});
                DrawCircleLinesV(centerPx, radius, {103, 232, 249, 240});
            } else {
                Color col = {80, 220, 80, (unsigned char)(hovered ? 200 : 100)};
                Vector2 tl = gridToScreen(c.x - portSizeCells * 0.5f, c.y - portSizeCells * 0.5f);
                DrawRectangleV(tl, {portSizePx, portSizePx}, col);
                DrawRectangleLinesEx({tl.x, tl.y, portSizePx, portSizePx}, 1.5f, {50, 255, 50, 220});
            }
        }

        auto outPorts = n.getWorldOutputs();
        const int hoveredOutputIdx = hitPort(n, gx, gy, true);
        for (size_t i = 0; i < outPorts.size(); ++i) {
            const auto& p = outPorts[i];
            bool hovered = ((int)i == hoveredOutputIdx);
            Vector2 c = getPortCenter(n, p);
            if (p.kind == TransportKind::Pipe) {
                Vector2 centerPx = gridToScreen(c.x, c.y);
                float radius = portSizePx * 0.42f;
                DrawCircleV(centerPx, radius, {59, 130, 246, (unsigned char)(hovered ? 215 : 120)});
                DrawCircleLinesV(centerPx, radius, {96, 165, 250, 240});
            } else {
                Color col = {220, 80, 80, (unsigned char)(hovered ? 200 : 100)};
                Vector2 tl = gridToScreen(c.x - portSizeCells * 0.5f, c.y - portSizeCells * 0.5f);
                DrawRectangleV(tl, {portSizePx, portSizePx}, col);
                DrawRectangleLinesEx({tl.x, tl.y, portSizePx, portSizePx}, 1.5f, {255, 50, 50, 220});
            }
        }
    }
}

void AppWindow::drawConnections(const std::vector<FacilityNode>& nodes, const std::vector<LogicNet>& nets, const std::vector<RoutedNet>& routedNets) {
    for (size_t i = 0; i < nets.size(); i++) {
        const auto& net = nets[i];
        bool success = true;
        int rSrcPort = net.srcPortIdx;
        int rDstPort = net.dstPortIdx;

        for (const auto& r : routedNets) {
            if (r.netIdx == (int)i) {
                success = r.success;
                if (r.srcPortIdx != -1) rSrcPort = r.srcPortIdx;
                if (r.dstPortIdx != -1) rDstPort = r.dstPortIdx;
                break;
            }
        }

        const FacilityNode* a = nullptr;
        const FacilityNode* b = nullptr;
        for (const auto& n : nodes) {
            if (n.id == net.srcId) a = &n;
            if (n.id == net.dstId) b = &n;
        }
        if (!a || !b) continue;

        Vector2 start = gridToScreen(a->centerX(), a->centerY());
        Vector2 end = gridToScreen(b->centerX(), b->centerY());

        if (rSrcPort >= 0) {
            auto outPorts = a->getWorldOutputs();
            if (rSrcPort < (int)outPorts.size()) {
                Vector2 c = getPortCenter(*a, outPorts[rSrcPort]);
                start = gridToScreen(c.x, c.y);
            }
        }
        
        if (rDstPort >= 0) {
            auto inPorts = b->getWorldInputs();
            if (rDstPort < (int)inPorts.size()) {
                Vector2 c = getPortCenter(*b, inPorts[rDstPort]);
                end = gridToScreen(c.x, c.y);
            }
        }

        if (success) {
            Color hintCol = (net.transport == TransportKind::Pipe)
                ? Color{56, 200, 255, 85}
                : Color{255, 255, 100, 60};
            DrawLineEx(start, end, 1.0f, hintCol);
        } else {
            Vector2 mid = {start.x, end.y};
            DrawLineEx(start, mid, 3.0f, {255, 50, 50, 200});
            DrawLineEx(mid, end, 3.0f, {255, 50, 50, 200});
            DrawCircleV(start, 3.5f, {255, 50, 50, 255});
            DrawCircleV(end, 3.5f, {255, 50, 50, 255});
        }
    }

    if (interact.connectingSrcNodeIdx != -1 && interact.connectingSrcNodeIdx < (int)nodes.size()) {
        const auto& srcNode = nodes[interact.connectingSrcNodeIdx];
        Vector2 start = gridToScreen(srcNode.centerX(), srcNode.centerY());
        if (interact.connectingSrcPortIdx != -1) {
            if (interact.connectingSrcIsOutput) {
                auto outPorts = srcNode.getWorldOutputs();
                if (interact.connectingSrcPortIdx < (int)outPorts.size()) {
                    const auto& p = outPorts[interact.connectingSrcPortIdx];
                    Vector2 c = getPortCenter(srcNode, p);
                    start = gridToScreen(c.x, c.y);
                }
            } else {
                auto inPorts = srcNode.getWorldInputs();
                if (interact.connectingSrcPortIdx < (int)inPorts.size()) {
                    const auto& p = inPorts[interact.connectingSrcPortIdx];
                    Vector2 c = getPortCenter(srcNode, p);
                    start = gridToScreen(c.x, c.y);
                }
            }
        }
        Vector2 end = GetScreenToWorld2D(GetMousePosition(), camera);
        Color previewCol = (interact.connectingSrcKind == TransportKind::Pipe)
            ? Color{40, 210, 255, 220}
            : Color{170, 255, 110, 200};
        DrawLineEx(start, end, 2.0f, previewCol);
    }
}

void AppWindow::drawRoutes(const std::vector<RoutedNet>& routedNets) {
    auto drawLayer = [&](bool isPipeLayer) {
        // Wider ground conveyor belts render underneath narrower overhead water pipes.
        const float lineWidth = isPipeLayer ? 3.2f : 6.0f;
        const float jointRadius = isPipeLayer ? 2.0f : 3.0f;
        const Color lineColor = isPipeLayer ? Color{40, 205, 255, 240} : Color{0, 225, 115, 200};
        const Color jointColor = isPipeLayer ? Color{125, 235, 255, 255} : Color{0, 195, 95, 240};

        for (const auto& rNet : routedNets) {
            if (!rNet.success || rNet.path.size() < 2) continue;
            if ((rNet.transport == TransportKind::Pipe) != isPipeLayer) continue;

            for (size_t i = 0; i < rNet.path.size() - 1; i++) {
                Vector2 p1 = gridToScreen(rNet.path[i].x + 0.5f, rNet.path[i].y + 0.5f);
                Vector2 p2 = gridToScreen(rNet.path[i+1].x + 0.5f, rNet.path[i+1].y + 0.5f);
                DrawLineEx(p1, p2, lineWidth, lineColor);
                DrawCircleV(p1, jointRadius, jointColor);
            }
            Vector2 pend = gridToScreen(rNet.path.back().x + 0.5f, rNet.path.back().y + 0.5f);
            DrawCircleV(pend, jointRadius, jointColor);
        }
    };

    drawLayer(false); // Conveyor belts underneath
    drawLayer(true);  // Water pipes on top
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
        {"ITEM_PORT_LIQUID_PURIFIER_1",{56, 189, 248, 255}},    // sky cyan
        {"ITEM_PORT_MIX_POOL_1",       {150, 100, 200, 255}},   // lavender
        {"ITEM_PORT_MIX_POOL_2",       {175, 115, 235, 255}},   // violet
        {"ITEM_PORT_THICKENER_1",      {200, 150, 100, 255}},   // tan
        {"ITEM_PORT_XIRANITE_OVEN_1",  {255, 50, 150, 255}},    // magenta
        {"ITEM_PORT_PHASE_TRANS_1",    {45, 212, 191, 255}},    // teal
        {"ITEM_PORT_PHASE_TRANS_2",    {20, 184, 166, 255}},    // dark teal
        {"ITEM_PORT_GAS_REACTOR_1",    {129, 140, 248, 255}},   // indigo
        {"ITEM_PORT_VAPORIZER_1",      {167, 139, 250, 255}},   // violet
        {"ITEM_PORT_MAGIC_BALANCER_1", {244, 114, 182, 255}},   // rose
        {"ITEM_PORT_PUMP_1",           {14, 165, 233, 255}},    // fluid pump
        {"ITEM_PORT_PUMP_2",           {2, 132, 199, 255}},     // acid pump
        {"ITEM_PORT_GAS_PUMP_1",       {99, 102, 241, 255}},    // gas extractor
        {"ITEM_PORT_LIQUID_STORAGER_1",{56, 178, 172, 255}},    // fluid tank
        {"ITEM_PORT_GAS_STORAGER_1",   {110, 120, 220, 255}},   // gas tank
        {"ITEM_PORT_UDPIPE_LOADER_1",  {34, 197, 235, 255}},    // conduit inlet
        {"ITEM_PORT_UDPIPE_LOADER_2",  {14, 165, 210, 255}},    // conduit inlet manifold
        {"ITEM_PORT_UDPIPE_UNLOADER_1",{59, 130, 246, 255}},    // conduit outlet
        {"ITEM_PORT_UDPIPE_UNLOADER_2",{37, 99, 235, 255}},     // conduit outlet manifold
        {"ITEM_PORT_DUMPER_1",         {6, 182, 212, 255}},     // fluid supply unit
        {"ITEM_PORT_SQUIRTER_1",       {103, 232, 249, 255}},   // sprinkler
        {"ITEM_PORT_POWER_DIFFUSER_1", {50, 150, 255, 255}},    // sky blue
        {"ITEM_PORT_POWER_DIFFUSER_2", {96, 185, 255, 255}},    // xiranite pylon
        {"ITEM_PORT_POWER_STA_1",      {250, 204, 21, 255}},    // thermal bank
        {"ITEM_PORT_LOG_HONGS_BUS_SOURCE", {255, 120, 180, 255}}, // depot bus port
        {"ITEM_PORT_LOG_HONGS_BUS", {220, 90, 150, 255}},         // depot bus section
        {LOG_BRIDGE_ID,                {80, 120, 255, 255}},    // belt bridge
        {LOG_CONVERGER_ID,             {255, 170, 60, 255}},    // converger
        {LOG_SPLITTER_ID,              {255, 220, 80, 255}},    // splitter
        {LOG_CONDITIONER_ID,           {245, 158, 11, 255}},    // item control port
        {LOG_PIPE_BRIDGE_ID,           {56, 189, 248, 255}},    // pipe bridge
        {LOG_PIPE_CONVERGER_ID,        {34, 211, 238, 255}},    // pipe converger
        {LOG_PIPE_SPLITTER_ID,         {96, 165, 250, 255}},    // pipe splitter
        {LOG_PIPE_CONDITIONER_ID,      {14, 165, 233, 255}},    // pipe control port
    };

    auto it = colorMap.find(typeId);
    if (it != colorMap.end()) return it->second;
    return {180, 180, 180, 255}; // gray fallback
}

void AppWindow::drawIOLines(const IOLineConfig& cfg, const FixedOutlineGrid& grid) {
    if (cfg.isWolong()) {
        const Color waterFill   = {14, 165, 233, 38};
        const Color waterBorder = {56, 189, 248, 190};
        auto drawBand = [&](float x0, float y0, float wCells, float hCells, const char* label) {
            Vector2 tl = gridToScreen(x0, y0);
            Rectangle rect = {tl.x, tl.y, wCells * CELL_SIZE, hCells * CELL_SIZE};
            DrawRectangleRec(rect, waterFill);
            DrawRectangleLinesEx(rect, 1.5f, waterBorder);
            DrawText(label, (int)(tl.x + 4), (int)(tl.y + 4), 10, waterBorder);
        };
        if (cfg.hasWaterSide(IOLineConfig::WATER_N)) drawBand(0.0f, -3.0f, (float)grid.width, 3.0f, "WATER N");
        if (cfg.hasWaterSide(IOLineConfig::WATER_E)) drawBand((float)grid.width, 0.0f, 3.0f, (float)grid.height, "WATER E");
        if (cfg.hasWaterSide(IOLineConfig::WATER_S)) drawBand(0.0f, (float)grid.height, (float)grid.width, 3.0f, "WATER S");
        if (cfg.hasWaterSide(IOLineConfig::WATER_W)) drawBand(-3.0f, 0.0f, 3.0f, (float)grid.height, "WATER W");
        return;
    }

    if (cfg.northLength() <= 0 && cfg.westLength() <= 0) return;

    // IO line visuals: translucent cyan fill + solid border, plus per-cell tick marks
    const Color fillCol   = {0, 200, 255, 40};   // translucent fill
    const Color borderCol = {0, 220, 255, 180};   // solid border
    const Color tickCol   = {0, 220, 255, 120};   // cell tick marks

    // --- North IO Line (horizontal strip OUTSIDE grid at y=-1) ---
    int northLen = cfg.northLength();
    if (northLen > 0) {
        int len = std::min(northLen, grid.width);
        Vector2 tl = gridToScreen(0.0f, -1.0f);
        Vector2 br = gridToScreen((float)len, 0.0f);  // 1 cell tall

        Rectangle rect = {tl.x, tl.y, br.x - tl.x, br.y - tl.y};
        DrawRectangleRec(rect, fillCol);
        DrawRectangleLinesEx(rect, 1.5f, borderCol);

        // Shade groups of 3 (valid Loader attachment positions)
        for (int x = 0; x < len; x += 3) {
            if (x + 3 > len) break;
            Vector2 cellTL = gridToScreen((float)x, -1.0f);
            DrawRectangleV(cellTL, {CELL_SIZE * 3.0f, CELL_SIZE}, {0, 220, 255, 60});
        }
        // Vertical tick lines between cells
        for (int x = 1; x < len; x++) {
            Vector2 from = gridToScreen((float)x, -1.0f);
            DrawLineEx(from, {from.x, from.y + CELL_SIZE}, 1.0f, tickCol);
        }

        // Label
        Vector2 labelPos = gridToScreen(0.15f, -0.88f);
        DrawText("N-IO", (int)labelPos.x, (int)labelPos.y, 8, {0, 220, 255, 200});
    }

    // --- West IO Line (vertical strip OUTSIDE grid at x=-1) ---
    int westLen = cfg.westLength();
    if (westLen > 0) {
        int len = std::min(westLen, grid.height);
        Vector2 tl = gridToScreen(-1.0f, 0.0f);
        Vector2 br = gridToScreen(0.0f, (float)len);  // 1 cell wide

        Rectangle rect = {tl.x, tl.y, br.x - tl.x, br.y - tl.y};
        DrawRectangleRec(rect, fillCol);
        DrawRectangleLinesEx(rect, 1.5f, borderCol);

        // Shade groups of 3 (valid Loader attachment positions)
        for (int y = 0; y < len; y += 3) {
            if (y + 3 > len) break;
            Vector2 cellTL = gridToScreen(-1.0f, (float)y);
            DrawRectangleV(cellTL, {CELL_SIZE, CELL_SIZE * 3.0f}, {0, 220, 255, 60});
        }
        // Horizontal tick lines between cells
        for (int y = 1; y < len; y++) {
            Vector2 from = gridToScreen(-1.0f, (float)y);
            DrawLineEx(from, {from.x + CELL_SIZE, from.y}, 1.0f, tickCol);
        }

        // Label
        Vector2 labelPos = gridToScreen(-0.88f, 0.5f);
        DrawText("W-IO", (int)labelPos.x, (int)labelPos.y, 8, {0, 220, 255, 200});
    }
}
