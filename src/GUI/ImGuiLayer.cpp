/** @file ImGuiLayer.cpp - Main control panel UI implemented via Dear ImGui. */
#include "ImGuiLayer.h"
#include "imgui.h"
#include "../Core/GameData.h"
#include <string>

void ImGuiLayer::render(const CompactorSA& sa, const CompactorMT& mt, const FixedOutlineGrid& grid,
                        const std::vector<FacilityNode>& nodes, const std::vector<LogicNet>& nets,
                        const std::vector<RoutedNet>& routedNets) {
    // Reset action flags
    requestStart = false;
    requestStop = false;
    requestReset = false;
    requestApplyBest = false;
    requestParallel = false;
    requestSave = false;
    requestLoad = false;
    requestUndo = false;
    requestAddFacility = false;

    ImGui::SetNextWindowPos(ImVec2(10, 10), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(350, 700), ImGuiCond_Always);

    ImGui::Begin("Endfield Factory Optimizer", nullptr, ImGuiWindowFlags_NoResize); // Fix width by disabling manual resize
    
    // Update panelRect for AppWindow drop-to-delete check
    ImVec2 pos = ImGui::GetWindowPos();
    ImVec2 size = ImGui::GetWindowSize();
    panelRect = { pos.x, pos.y, size.x, size.y };

    ImGui::PushItemWidth(ImGui::GetWindowWidth() * 0.5f); // Limit items to 60% of window width

    if (ImGui::BeginTabBar("MainTabs")) {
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

        if (ImGui::BeginTabItem("Controls")) {

    // --- File IO ---
    ImGui::SeparatorText("File & Project");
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
    ImGui::Checkbox("Dynamic Port Routing", &saConfig.enableDynamicPorts);

    if (!sa.isRunning && !mt.isRunning()) {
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
        if (ImGui::Button(mt.isRunning() ? "Abort Parallel SA" : "Stop Single-Thread", ImVec2(-1, 0))) {
            requestStop = true;
        }
    }

    // Show "Apply Best Result" button if valid result is available
    if (sa.hasBestState()) {
        // Show grid dimensions if they differ from current
        bool gridDiffers = (sa.bestGridWidth != grid.width || sa.bestGridHeight != grid.height);
        
        std::string buttonText = "Apply Best Result";
        if (gridDiffers) {
            char buf[32];
            snprintf(buf, sizeof(buf), " %dx%d", sa.bestGridWidth, sa.bestGridHeight);
            buttonText += buf;
        }
        
        if (ImGui::Button(buttonText.c_str(), ImVec2(-1, 0))) {
            requestApplyBest = true;
        }
    }

    // --- Stats ---
    ImGui::SeparatorText("Stats");
    ImGui::Text("Temperature: %.2f", sa.temperature);
    ImGui::Text("Iteration:   %d", sa.iterationCount.load());
    ImGui::Text("Energy:      %lld", (long long)sa.currentState.energy);

    ImGui::Text("Status:      ");
    ImGui::SameLine();
    if (sa.isRunning) {
        ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.0f, 1.0f), "OPTIMIZING (ST)");
    } else if (mt.isRunning()) {
        ImGui::TextColored(ImVec4(0.0f, 0.8f, 1.0f, 1.0f), "OPTIMIZING (MT: %d)", threadCount);
    } else if (isStale) {
        ImGui::TextColored(ImVec4(0.7f, 0.7f, 0.7f, 1.0f), "NO"); // gray
    } else {
        int overlap = sa.calcOverlapArea();
        int oob = sa.grid ? sa.grid->calcOutOfBoundsPenalty(nodes) : 0;

        if (overlap > 0 || oob > 0 || sa.currentState.curUnrouted > 0) {
            ImGui::TextColored(ImVec4(1.0f, 0.3f, 0.3f, 1.0f), "FAIL"); // red
        } else {
            ImGui::TextColored(ImVec4(0.3f, 1.0f, 0.3f, 1.0f), "SUCCESS"); // green
        }
    }
    if (sa.bestState.energy < 1000000000000000LL) {
        ImGui::Text("Best Energy: %lld", (long long)sa.bestState.energy);
    } else {
        ImGui::Text("Best Energy: N/A");
    }

    // Breakdown
    if (nodes.size() > 0) {
        ImGui::Text("  Wire Length: %d", sa.calcWireLength());
        ImGui::Text("  Overlap Area: %d", sa.calcOverlapArea());
        ImGui::Text("  OOB Penalty: %d", grid.calcOutOfBoundsPenalty(nodes));
        ImGui::Text("  Routing Failures: %d", sa.currentState.curUnrouted);
        ImGui::Text("  Bends Count: %d", sa.currentState.curBends);
        ImGui::Text("  Intersects Count: %d", sa.currentState.curIntersections);
        ImGui::Text("  Unpowered Penalty: %d", sa.currentState.curPowerPenalty);
    }

    ImGui::Separator();
    ImGui::Text("Nodes: %d | Nets: %d", (int)nodes.size(), (int)nets.size());
    ImGui::Text("FPS: %.0f", ImGui::GetIO().Framerate);

            ImGui::EndTabItem();
        } // End of "Controls" tab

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
            dragFacilityId = ""; // Clear if dropped invalidly (e.g. over UI)
        }
    }
    
    // Safety cleanup: keep dragFacilityId only if a request is pending for main()
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !requestAddFacility) {
        dragFacilityId = "";
    }

    ImGui::PopItemWidth();
    ImGui::End();
}
