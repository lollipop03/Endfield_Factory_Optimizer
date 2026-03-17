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
    ImGui::SetNextWindowSize(ImVec2(320, 520), ImGuiCond_FirstUseEver);

    ImGui::Begin("Endfield Factory Optimizer", nullptr, ImGuiWindowFlags_AlwaysAutoResize);

    // --- Layout Generator ---
    ImGui::SeparatorText("Layout Generator");
    ImGui::SliderInt("Node Count", &nodeCount, 5, 40);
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
    ImGui::SliderInt("Width", &gridWidth, 10, 80);
    ImGui::SliderInt("Height", &gridHeight, 10, 80);

    // --- SA Parameters ---
    ImGui::SeparatorText("SA Parameters");
    ImGui::SliderFloat("Init Temp", &initialTemp, 100.0f, 5000.0f, "%.0f");
    ImGui::SliderFloat("Cooling Rate", &coolingRate, 0.990f, 0.9999f, "%.4f");
    ImGui::SliderInt("Steps/Frame", &stepsPerFrame, 100, 5000);

    ImGui::SeparatorText("Energy Weights");
    ImGui::SliderFloat("Wire (alpha)", &alpha, 0.1f, 10.0f, "%.1f");
    ImGui::SliderFloat("Overlap (beta)", &beta, 10.0f, 500.0f, "%.0f");
    ImGui::SliderFloat("OOB (gamma)", &gamma, 10.0f, 500.0f, "%.0f");

    // --- Controls ---
    ImGui::SeparatorText("Controls");

    if (!sa.isRunning) {
        if (ImGui::Button("Start Compaction", ImVec2(-1, 0))) {
            requestStart = true;
        }
    } else {
        if (ImGui::Button("Stop", ImVec2(-1, 0))) {
            requestStop = true;
        }
    }

    if (ImGui::Button("Reset", ImVec2(150, 0))) {
        requestReset = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Apply Best", ImVec2(-1, 0))) {
        requestApplyBest = true;
    }

    // --- Status ---
    ImGui::SeparatorText("Status");
    ImGui::Text("Running: %s", sa.isRunning ? "YES" : "NO");
    ImGui::Text("Iteration: %d", sa.iterationCount);
    ImGui::Text("Temperature: %.4f", sa.temperature);
    ImGui::Text("Current Energy: %.1f", sa.currentEnergy);
    ImGui::Text("Best Energy: %.1f", sa.bestEnergy);

    // Breakdown
    if (nodes.size() > 0) {
        ImGui::Text("  Wire Length: %.1f", sa.calcWireLength());
        ImGui::Text("  Overlap Area: %.0f", sa.calcOverlapArea());
        ImGui::Text("  OOB Penalty: %.0f", grid.calcOutOfBoundsPenalty(nodes));
    }

    ImGui::Separator();
    ImGui::Text("Nodes: %d | Nets: %d", (int)nodes.size(), (int)nets.size());
    ImGui::Text("FPS: %.0f", ImGui::GetIO().Framerate);

    ImGui::End();
}
