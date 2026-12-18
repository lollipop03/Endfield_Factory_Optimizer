/** @file ImGuiLayer.cpp - Main control panel UI implemented via Dear ImGui. */
#include "native-gui/ImGuiLayer.h"
#include "imgui.h"
#include "core/GameData.h"
#include <string>

void ImGuiLayer::render(const CompactorSA& sa, const CompactorMT& mt, const FixedOutlineGrid& grid,
                        const std::vector<FacilityNode>& nodes, const std::vector<LogicNet>& nets,
                        const std::vector<RoutedNet>& routedNets,
                        bool parallelRunning) {
    (void)routedNets;
    using namespace OptimizerHelpers::Defaults;

    const bool mtActive = parallelRunning || mt.isRunning();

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
    ioLineConfigChanged = false;
    if (!ioLineConfig.enabled) {
        ioLineConfig.enabled = true;
        ioLineConfigChanged = true;
    }

    ImGui::SetNextWindowPos(ImVec2(10, 10), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(350, 700), ImGuiCond_Always);

    ImGui::Begin("Endfield Factory Optimizer", nullptr, ImGuiWindowFlags_NoResize); // Fix width by disabling manual resize
    
    // Update panelRect for AppWindow drop-to-delete check
    ImVec2 pos = ImGui::GetWindowPos();
    ImVec2 size = ImGui::GetWindowSize();
    panelRect = { pos.x, pos.y, size.x, size.y };

    ImGui::PushItemWidth(ImGui::GetWindowWidth() * 0.5f); // Limit items to 50% of window width

    if (ImGui::BeginTabBar("MainTabs")) {
        if (ImGui::BeginTabItem("Facilities")) {
            ImGui::Text("Drag and drop facilities to place them");
            ImGui::Separator();
            
            for (const auto& ft : GameData::instance().getFacilityTypes()) {
                const bool blocked = (!ioLineConfig.isWolong() && ft.wolongOnly);
                if (blocked) ImGui::BeginDisabled();
                std::string label = blocked ? (ft.displayName + " [Wolong]") : ft.displayName;
                ImGui::Selectable(label.c_str());
                if (!blocked && ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID | ImGuiDragDropFlags_SourceNoPreviewTooltip)) {
                    // Set payload to carry the id string
                    ImGui::SetDragDropPayload("FACILITY_DRAG", ft.id.c_str(), ft.id.length() + 1);
                    ImGui::EndDragDropSource();
                }
                if (blocked) ImGui::EndDisabled();
            }
            ImGui::EndTabItem();
        } // End of "Facilities" tab

        if (ImGui::BeginTabItem("Region / IO")) {
            ImGui::SeparatorText("Region Mode");
            int regionInt = static_cast<int>(ioLineConfig.region);
            if (ImGui::RadioButton("Valley IV", &regionInt, static_cast<int>(RegionMode::ValleyIV))) {
                ioLineConfig.region = RegionMode::ValleyIV;
                ioLineConfigChanged = true;
            }
            ImGui::SameLine();
            if (ImGui::RadioButton("Wolong (Wuling)", &regionInt, static_cast<int>(RegionMode::Wolong))) {
                ioLineConfig.region = RegionMode::Wolong;
                ioLineConfigChanged = true;
            }

            ImGui::Spacing();
            if (!ioLineConfig.isWolong()) {
                ImGui::SeparatorText("Valley IV IO Lines");
                ImGui::Text("Active directions: North (N) and West (W)");
                ImGui::Spacing();

                const float btnSize = 36.0f;
                const ImVec2 btnSz(btnSize, btnSize);
                const char* labels[9] = {"NW", "N", "NE", "W", "·", "E", "SW", "S", "SE"};
                const bool functional[9] = {false, true, false, true, false, false, false, false, false};

                for (int row = 0; row < 3; row++) {
                    for (int col = 0; col < 3; col++) {
                        int idx = row * 3 + col;
                        if (col > 0) ImGui::SameLine();

                        if (!functional[idx]) {
                            ImGui::BeginDisabled();
                            ImGui::Button(labels[idx], btnSz);
                            ImGui::EndDisabled();
                        } else {
                            bool active = (ioLineConfig.lengths[idx] > 0);
                            if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.65f, 0.85f, 0.8f));
                            ImGui::Button(labels[idx], btnSz);
                            if (active) ImGui::PopStyleColor();
                        }
                    }
                }

                ImGui::Spacing();
                ImGui::SeparatorText("Line Lengths");

                if (ImGui::SliderInt("North Length", &ioLineConfig.lengths[IOLineConfig::DIR_N], MIN_IO_LENGTH, MAX_IO_LENGTH)) {
                    ioLineConfigChanged = true;
                }
                if (ImGui::SliderInt("West Length", &ioLineConfig.lengths[IOLineConfig::DIR_W], MIN_IO_LENGTH, MAX_IO_LENGTH)) {
                    ioLineConfigChanged = true;
                }

                ImGui::Spacing();
                ImGui::TextColored(ImVec4(0.0f, 0.85f, 1.0f, 1.0f),
                    "N: %d cells   W: %d cells",
                    ioLineConfig.northLength(), ioLineConfig.westLength());
            } else {
                ImGui::SeparatorText("External Water Entry Sides");
                if (ImGui::Checkbox("North (top)", &ioLineConfig.waterSides[IOLineConfig::WATER_N])) ioLineConfigChanged = true;
                if (ImGui::Checkbox("East (right)", &ioLineConfig.waterSides[IOLineConfig::WATER_E])) ioLineConfigChanged = true;
                if (ImGui::Checkbox("South (bottom)", &ioLineConfig.waterSides[IOLineConfig::WATER_S])) ioLineConfigChanged = true;
                if (ImGui::Checkbox("West (left)", &ioLineConfig.waterSides[IOLineConfig::WATER_W])) ioLineConfigChanged = true;
                ImGui::TextWrapped("External pumps dock outside enabled sides; Depot Bus Sections connect transitively to a Depot Bus Port.");
            }

            ImGui::EndTabItem();
        } // End of "Region / IO" tab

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
    if (ImGui::SliderInt("Width", &gridWidth, GUI_MIN_GRID_SIZE, GUI_MAX_GRID_SIZE)) { isStale = true; boundsChanged = true; }
    if (ImGui::SliderInt("Height", &gridHeight, GUI_MIN_GRID_SIZE, GUI_MAX_GRID_SIZE)) { isStale = true; boundsChanged = true; }

    // --- SA Parameters ---
    ImGui::SeparatorText("SA Parameters");
    if (ImGui::SliderFloat("Init Temp", &saConfig.initialTemp, MIN_INITIAL_TEMP, GUI_MAX_INITIAL_TEMP, "%.0f")) isStale = true;
    if (ImGui::SliderFloat("Cooling Rate", &saConfig.coolingRate, MIN_COOLING_RATE, MAX_COOLING_RATE, "%.5f")) isStale = true;
    ImGui::SliderInt("Steps/Frame (ST-SA)", &stepsPerFrame, MIN_STEPS_PER_FRAME, MAX_STEPS_PER_FRAME);
    ImGui::SliderInt("Threads (MT-SA)", &threadCount, MIN_GUI_THREADS, MAX_GUI_THREADS);

    // --- Controls ---
    ImGui::SeparatorText("Controls");
    ImGui::Checkbox("Auto-Shrink Box", &autoShrink);
    ImGui::Checkbox("Enable LP Compaction", &enableLP);
    ImGui::Checkbox("Dynamic Port Routing", &saConfig.enableDynamicPorts);
    ImGui::Checkbox("Auto-Manage Pylons", &autoManagePylons);

    if (!sa.isRunning && !mtActive) {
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
        if (ImGui::Button(mtActive ? "Abort Parallel SA" : "Stop Single-Thread", ImVec2(-1, 0))) {
            requestStop = true;
        }
    }

    const auto snap = sa.getStatsSnapshot();

    // Show "Apply Best Result" button if valid result is available
    if (snap.hasBestValid) {
        bool gridDiffers = (snap.bestValidGridW != snap.gridW || snap.bestValidGridH != snap.gridH);
        
        std::string buttonText = "Apply Best Valid Result";
        if (gridDiffers) {
            char buf[32];
            snprintf(buf, sizeof(buf), " %dx%d", snap.bestValidGridW, snap.bestValidGridH);
            buttonText += buf;
        }
        
        if (ImGui::Button(buttonText.c_str(), ImVec2(-1, 0))) {
            requestApplyBest = true;
        }
    }

    // --- Stats ---
    ImGui::SeparatorText("Stats");
    ImGui::Text("Temperature: %.4f", snap.temperature);
    ImGui::Text("Iteration:   %d", sa.iterationCount.load());
    ImGui::Text("Energy:      %lld", (long long)snap.energy);

    ImGui::Text("Status:      ");
    ImGui::SameLine();
    if (sa.isRunning) {
        ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.0f, 1.0f), "OPTIMIZING (ST)");
    } else if (mtActive) {
        ImGui::TextColored(ImVec4(0.0f, 0.8f, 1.0f, 1.0f), "OPTIMIZING (MT: %d)", threadCount);
    } else if (isStale) {
        ImGui::TextColored(ImVec4(0.7f, 0.7f, 0.7f, 1.0f), "NO"); // gray
    } else if (!snap.isValid) {
        ImGui::TextColored(ImVec4(1.0f, 0.3f, 0.3f, 1.0f), "FAIL"); // red
    } else {
        ImGui::TextColored(ImVec4(0.3f, 1.0f, 0.3f, 1.0f), "SUCCESS"); // green
    }
    if (snap.hasBest) {
        ImGui::Text("Best Energy: %lld", (long long)snap.bestEnergy);
    } else {
        ImGui::Text("Best Energy: N/A");
    }

    // Breakdown (reads synchronized state metrics, matching CLI statistics)
    if (!nodes.empty()) {
        ImGui::Text("  Wire Length: %d", snap.wireLen);
        ImGui::Text("  Overlap Area: %d", snap.overlap);
        ImGui::Text("  OOB Penalty: %d", snap.oob);
        ImGui::Text("  Routing Failures: %d", snap.unrouted);
        ImGui::Text("  Bends Count: %d", snap.bends);
        ImGui::Text("  Unpowered Penalty: %d", snap.powerPenalty);
        ImGui::Text("  IO Line Penalty: %d", snap.ioLinePenalty);
    }

    ImGui::Separator();
    ImGui::Text("Nodes: %d | Nets: %d", (int)nodes.size(), (int)nets.size());
    ImGui::Text("FPS: %.0f", ImGui::GetIO().Framerate);

            ImGui::EndTabItem();
        } // End of "Controls" tab

        ImGui::EndTabBar();
    }

    ImGui::Separator();
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("Unofficial fan-made project");
    ImGui::TextWrapped("Arknights: Endfield (c) Hypergryph / Gryphline");
    ImGui::PopStyleColor();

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
    
    // Safety cleanup: keep dragFacilityId only if a request is pending for main loop
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !requestAddFacility) {
        dragFacilityId = "";
    }

    ImGui::PopItemWidth();
    ImGui::End();
}
