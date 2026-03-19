/** @file ImGuiLayer.cpp - Main control panel UI implemented via Dear ImGui. */
#include "ImGuiLayer.h"
#include "imgui.h"

void ImGuiLayer::render(const CompactorSA& sa, const FixedOutlineGrid& grid,
                        const std::vector<FacilityNode>& nodes, const std::vector<LogicNet>& nets) {
    // Reset action flags
    requestGenerate = false;
    requestStart = false;
    requestStop = false;
    requestReset = false;
    requestApplyBest = false;

    ImGui::SetNextWindowPos(ImVec2(10, 10), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(320, 600), ImGuiCond_Always); // Force width to 320

    ImGui::Begin("Endfield Factory Optimizer", nullptr, ImGuiWindowFlags_NoResize); // Fix width by disabling manual resize

    ImGui::PushItemWidth(ImGui::GetWindowWidth() * 0.6f); // Limit items to 60% of window width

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
    if (ImGui::SliderFloat("Init Temp", &initialTemp, 100.0f, 5000.0f, "%.0f")) isStale = true;
    if (ImGui::SliderFloat("Cooling Rate", &coolingRate, 0.9980f, 0.9999f, "%.4f")) isStale = true;
    ImGui::SliderInt("Steps/Frame", &stepsPerFrame, 1, 500);

    ImGui::SeparatorText("Energy Weights");
    if (ImGui::SliderFloat("Wire (Alpha)", &alpha, 0.0f, 10.0f, "%.1f")) isStale = true;
    if (ImGui::SliderFloat("Overlap (Beta)", &beta, 0.0f, 500.0f, "%.0f")) isStale = true;
    if (ImGui::SliderFloat("OOB (Gamma)", &gamma, 0.0f, 500.0f, "%.0f")) isStale = true;
    if (ImGui::SliderFloat("Spacing (Delta)", &delta, 0.0f, 200.0f, "%.0f")) isStale = true;
    if (ImGui::SliderFloat("Routing (Epsilon)", &epsilon, 0.0f, 2000.0f, "%.0f")) isStale = true;
    if (ImGui::SliderFloat("Bends (Zeta)", &zeta, 0.0f, 100.0f, "%.1f")) isStale = true;
    if (ImGui::SliderFloat("Intersects (Eta)", &eta, 0.0f, 200.0f, "%.1f")) isStale = true;

    // --- Controls ---
    ImGui::SeparatorText("Controls");
    ImGui::Checkbox("Auto-Shrink Box", &autoShrink);
    ImGui::Checkbox("Enable LP Compaction", &enableLP);

    if (!sa.isRunning) {
        if (ImGui::Button("Start Compaction", ImVec2(-1, 0))) {
            requestStart = true;
            isStale = false;
        }

        if (!sa.snapshotState.empty()) {
            if (ImGui::Button("Undo Optimization", ImVec2(-1, 0))) {
                requestUndo = true;
                isStale = true;
            }
        }
    } else {
        if (ImGui::Button("Stop", ImVec2(-1, 0))) {
            requestStop = true;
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
    ImGui::Text("Iteration:   %d", sa.iterationCount);
    ImGui::Text("Energy:      %.2f", sa.currentEnergy);

    ImGui::Text("Status:      ");
    ImGui::SameLine();
    if (sa.isRunning) {
        ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.0f, 1.0f), "OPTIMIZING"); // yellow
    } else if (isStale) {
        ImGui::TextColored(ImVec4(0.7f, 0.7f, 0.7f, 1.0f), "NO"); // gray
    } else {
        float overlap = sa.calcOverlapArea();
        float oob = sa.grid ? sa.grid->calcOutOfBoundsPenalty(*sa.nodes) : 0.0f;
        float conn = sa.calcConnectionPenalty();

        if (overlap > 0 || oob > 0 || conn > 0) {
            ImGui::TextColored(ImVec4(1.0f, 0.3f, 0.3f, 1.0f), "FAIL"); // red
        } else {
            ImGui::TextColored(ImVec4(0.3f, 1.0f, 0.3f, 1.0f), "SUCCESS"); // green
        }
    }
    ImGui::Text("Best Energy: %.1f", sa.bestEnergy);

    // Breakdown
    if (nodes.size() > 0) {
        ImGui::Text("  Wire Length: %.1f", sa.calcWireLength());
        ImGui::Text("  Overlap Area: %.0f", sa.calcOverlapArea());
        ImGui::Text("  OOB Penalty: %.0f", grid.calcOutOfBoundsPenalty(nodes));
        ImGui::Text("  Conn. Violations: %.0f", sa.calcConnectionPenalty());
        ImGui::Text("  Bends Count: %.0f", sa.curBends);
        ImGui::Text("  Intersects Count: %.0f", sa.curIntersections);
    }

    ImGui::Separator();
    ImGui::Text("Nodes: %d | Nets: %d", (int)nodes.size(), (int)nets.size());
    ImGui::Text("FPS: %.0f", ImGui::GetIO().Framerate);

    ImGui::PopItemWidth();
    ImGui::End();
}
