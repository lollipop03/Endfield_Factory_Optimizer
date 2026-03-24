/** @file BlueprintParser.cpp - Facility layout serialization and mock generation logic. */
#include "BlueprintParser.h"
#include "GameData.h"
#include <random>
#include <algorithm>
#include <fstream>
#include <nlohmann/json.hpp>
#include <iostream>

using json = nlohmann::json;

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(FacilityNode, id, typeId, baseW, baseH, x, y, rotation, recipeId, connectedNodeIds)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(LogicNet, srcId, dstId, itemId)

BlueprintParser::Layout BlueprintParser::generateMockLayout(int nodeCount, int scatterWidth, int scatterHeight) {
    Layout layout;
    auto& gd = GameData::instance();
    const auto& facilityTypes = gd.getFacilityTypes();

    std::mt19937 rng(std::random_device{}());
    std::uniform_int_distribution<int> typeDist(0, (int)facilityTypes.size() - 1);
    std::uniform_int_distribution<int> xDist(0, scatterWidth);
    std::uniform_int_distribution<int> yDist(0, scatterHeight);
    std::uniform_int_distribution<int> rotDist(0, 3);

    // 1. Create nodes with random types, positions, and valid recipes
    for (int i = 0; i < nodeCount; i++) {
        FacilityNode node;
        node.id = i;
        const auto& ft = facilityTypes[typeDist(rng)];
        node.typeId = ft.id;
        node.baseW = ft.gridW;
        node.baseH = ft.gridH;
        node.x = xDist(rng);
        node.y = yDist(rng);
        node.rotation = rotDist(rng) * 90;

        auto recipes = gd.getRecipesForFacility(ft.id);
        if (!recipes.empty()) {
            std::uniform_int_distribution<int> recipeDist(0, (int)recipes.size() - 1);
            node.recipeId = recipes[recipeDist(rng)]->id;
        }

        layout.nodes.push_back(node);
    }

    // 2. Create logical connections (nets) based on recipe matching (Producer -> Consumer)
    std::uniform_int_distribution<int> nodeDist(0, nodeCount - 1);
    int netCount = std::max(nodeCount - 1, nodeCount * 3 / 2);

    std::vector<int> inputCount(nodeCount, 0);
    std::vector<int> outputCount(nodeCount, 0);

    // First, try to create logical connections based on recipe matching
    for (int i = 0; i < nodeCount; i++) {
        if (outputCount[i] >= 2) continue;
        const auto* recipe = gd.getRecipe(layout.nodes[i].recipeId);
        if (!recipe) continue;

        for (const auto& output : recipe->outputs) {
            // Find a node that consumes this output
            for (int j = 0; j < nodeCount; j++) {
                if (i == j) continue;
                if (inputCount[j] >= 3) continue;
                
                const auto* otherRecipe = gd.getRecipe(layout.nodes[j].recipeId);
                if (!otherRecipe) continue;

                for (const auto& input : otherRecipe->inputs) {
                    if (input.itemId == output.itemId) {
                        LogicNet net;
                        net.srcId = layout.nodes[i].id;
                        net.dstId = layout.nodes[j].id;
                        net.itemId = output.itemId;
                        layout.nets.push_back(net);
                        layout.nodes[i].connectedNodeIds.push_back(j);
                        layout.nodes[j].connectedNodeIds.push_back(i);
                        
                        outputCount[i]++;
                        inputCount[j]++;
                        goto nextOutput;
                    }
                }
            }
            nextOutput:;
        }
    }

    // Add some random connections if we don't have enough to form a chain
    int extraNets = std::max(0, netCount - (int)layout.nets.size());
    for (int i = 0; i < extraNets; i++) {
        int a = nodeDist(rng);
        int b = nodeDist(rng);
        if (a == b) continue;
        if (outputCount[a] >= 2 || inputCount[b] >= 2) continue;

        LogicNet net;
        net.srcId = layout.nodes[a].id;
        net.dstId = layout.nodes[b].id;
        net.itemId = "misc_connection";
        layout.nets.push_back(net);
        layout.nodes[a].connectedNodeIds.push_back(b);
        layout.nodes[b].connectedNodeIds.push_back(a);
        
        outputCount[a]++;
        inputCount[b]++;
    }

    return layout;
}

bool BlueprintParser::saveLayout(const Layout& layout, const std::string& path) {
    try {
        json j;
        j["nodes"] = layout.nodes;
        j["nets"] = layout.nets;

        std::ofstream file(path);
        if (!file.is_open()) return false;
        file << j.dump(4);
        return true;
    } catch (const std::exception& e) {
        std::cerr << "Failed to save layout: " << e.what() << std::endl;
        return false;
    }
}

bool BlueprintParser::loadLayout(Layout& layout, const std::string& path) {
    try {
        std::ifstream file(path);
        if (!file.is_open()) return false;

        json j = json::parse(file);
        layout.nodes = j.value("nodes", std::vector<FacilityNode>{});
        layout.nets = j.value("nets", std::vector<LogicNet>{});

        return true;
    } catch (const std::exception& e) {
        std::cerr << "Failed to load layout: " << e.what() << std::endl;
        return false;
    }
}
