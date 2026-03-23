/** @file ImGuiLayer.cpp - Main control panel UI implemented via Dear ImGui. */
#include "ImGuiLayer.h"
#include "imgui.h"
#include "../Core/GameData.h"

void ImGuiLayer::render(const CompactorSA& sa, const FixedOutlineGrid& grid,
                        const std::vector<FacilityNode>& nodes, const std::vector<LogicNet>& nets,
                        const std::vector<RoutedNet>& routedNets) {
    // Reset action flags
    requestGenerate = false;
    requestStart = false;
    requestStop = false;
    requestReset = false;
    requestApplyBest = false;

    ImGui::SetNextWindowPos(ImVec2(10, 10), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(350, 700), ImGuiCond_Always);

    ImGui::Begin("Endfield Factory Optimizer", nullptr, ImGuiWindowFlags_NoResize); // Fix width by disabling manual resize

    ImGui::PushItemWidth(ImGui::GetWindowWidth() * 0.5f); // Limit items to 60% of window width

    if (ImGui::BeginTabBar("MainTabs")) {
        if (ImGui::BeginTabItem("Controls")) {

    // --- Layout Generator ---
    ImGui::SeparatorText("Layout Generator");
    ImGui::SliderInt("Node Count", &nodeCount, 5, 40);
    ImGui::Checkbox("Pre-Optimize", &preOptimize);
    if (ImGui::Button("Generate Layout", ImVec2(-1, 0))) {
        requestGenerate = true;
    }

    ImGui::InputText("Filename", filename, sizeof(filename));
    if (ImGui::Button("Save Layout", ImVec2(150, 0))) {
        requestSave = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Load Layout", ImVec2(-1, 0))) {
        requestLoad = true;
    }

    // --- Grid Settings ---
    ImGui::SeparatorText("Target Box");
    if (ImGui::SliderInt("Width", &gridWidth, 10, 50)) { isStale = true; boundsChanged = true; }
    if (ImGui::SliderInt("Height", &gridHeight, 10, 50)) { isStale = true; boundsChanged = true; }

    // --- SA Parameters ---
    ImGui::SeparatorText("SA Parameters");
    if (ImGui::SliderFloat("Init Temp", &saConfig.initialTemp, 100.0f, 5000.0f, "%.0f")) isStale = true;
    if (ImGui::SliderFloat("Cooling Rate", &saConfig.coolingRate, 0.9980f, 0.9999f, "%.4f")) isStale = true;
    ImGui::SliderInt("Steps/Frame (ST-SA)", &stepsPerFrame, 1, 500);
    ImGui::SliderInt("Threads (MT-SA)", &threadCount, 1, 8);

    // --- Controls ---
    ImGui::SeparatorText("Controls");
    ImGui::Checkbox("Auto-Shrink Box", &autoShrink);
    ImGui::Checkbox("Enable LP Compaction", &enableLP);

    if (!sa.isRunning && !sa.isParallelRunning) {
        if (ImGui::Button("Start ST-SA", ImVec2(120, 0))) {
            requestStart = true;
            isStale = false;
        }
        ImGui::SameLine();
        if (ImGui::Button("Start MT-SA", ImVec2(-1, 0))) {
            requestParallel = true;
            isStale = false;
        }

        if (!sa.snapshotState.empty()) {
            if (ImGui::Button("Undo Optimization", ImVec2(-1, 0))) {
                requestUndo = true;
                isStale = true;
            }
        }
    } else {
        if (ImGui::Button(sa.isParallelRunning ? "Abort Parallel SA" : "Stop Single-Thread", ImVec2(-1, 0))) {
            if (sa.isRunning) requestStop = true;
            if (sa.isParallelRunning) sa.requestAbort = true;
        }
    }

    if (sa.bestEnergy < 1e17f) {
        if (ImGui::Button("Apply Best Result", ImVec2(-1, 0))) {
            requestApplyBest = true;
        }
    }

    // --- Stats ---
    ImGui::SeparatorText("Stats");
    ImGui::Text("Temperature: %.2f", sa.temperature);
    ImGui::Text("Iteration:   %d", sa.iterationCount.load());
    ImGui::Text("Energy:      %.2f", sa.currentEnergy);

    ImGui::Text("Status:      ");
    ImGui::SameLine();
    if (sa.isRunning) {
        ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.0f, 1.0f), "OPTIMIZING (ST)");
    } else if (sa.isParallelRunning) {
        ImGui::TextColored(ImVec4(0.0f, 0.8f, 1.0f, 1.0f), "OPTIMIZING (MT: %d)", sa.threadCount);
    } else if (isStale) {
        ImGui::TextColored(ImVec4(0.7f, 0.7f, 0.7f, 1.0f), "NO"); // gray
    } else {
        float overlap = sa.calcOverlapArea();
        float oob = sa.grid ? sa.grid->calcOutOfBoundsPenalty(nodes) : 0.0f;
        float conn = sa.calcConnectionPenalty();

        if (overlap > 0 || oob > 0 || conn > 0 || sa.curUnrouted > 0) {
            ImGui::TextColored(ImVec4(1.0f, 0.3f, 0.3f, 1.0f), "FAIL"); // red
        } else {
            ImGui::TextColored(ImVec4(0.3f, 1.0f, 0.3f, 1.0f), "SUCCESS"); // green
        }
    }
    ImGui::Text("Best Energy: %.1f", sa.bestEnergy);
    if (sa.bestValidEnergy < 1e17f) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(0.3f, 1.0f, 0.3f, 1.0f), " (Valid: %.1f)", sa.bestValidEnergy);
    }

    // Breakdown
    if (nodes.size() > 0) {
        ImGui::Text("  Wire Length: %.1f", sa.calcWireLength());
        ImGui::Text("  Overlap Area: %.0f", sa.calcOverlapArea());
        ImGui::Text("  OOB Penalty: %.0f", grid.calcOutOfBoundsPenalty(nodes));
        float conn = sa.calcConnectionPenalty();
        ImGui::Text("  Conn. Violations: %.0f", conn);
        ImGui::Text("  Routing Failures: %d", sa.curUnrouted);
        ImGui::Text("  Bends Count: %.0f", sa.curBends);
        ImGui::Text("  Intersects Count: %.0f", sa.curIntersections);
    }

    ImGui::Separator();
    ImGui::Text("Nodes: %d | Nets: %d", (int)nodes.size(), (int)nets.size());
    ImGui::Text("FPS: %.0f", ImGui::GetIO().Framerate);

            ImGui::EndTabItem();
        } // End of "Controls" tab

        if (ImGui::BeginTabItem("Facilities")) {
            ImGui::Text("Drag and drop facilities to place them");
            ImGui::Separator();
            
            for (const auto& ft : GameData::instance().getFacilityTypes()) {
                ImGui::Selectable(ft.displayName.c_str());
                if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID | ImGuiDragDropFlags_SourceNoPreviewTooltip)) {
                    // Set payload to carry the id string
                    ImGui::SetDragDropPayload("FACILITY_DRAG", ft.id.c_str(), ft.id.length() + 1);
                    ImGui::EndDragDropSource();
                }
            }
            ImGui::EndTabItem();
        } // End of "Facilities" tab

        ImGui::EndTabBar();
    }

    // Handle drag and drop on Raylib canvas
    if (const ImGuiPayload* payload = ImGui::GetDragDropPayload()) {
        if (payload->IsDataType("FACILITY_DRAG")) {
            dragFacilityId = (const char*)payload->Data;
        }
    }
    
    if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
        if (!dragFacilityId.empty() && !ImGui::GetIO().WantCaptureMouse) {
            requestAddFacility = true;
            dropPos = GetMousePosition();
        } else {
            dragFacilityId = ""; // Clear if dropped invalidly
        }
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !requestAddFacility) {
        dragFacilityId = ""; // Ensure it's cleared when not dragging
    }

    ImGui::PopItemWidth();
    ImGui::End();
}
