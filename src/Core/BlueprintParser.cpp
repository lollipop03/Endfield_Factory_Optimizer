#include "BlueprintParser.h"
#include "GameData.h"
#include <random>
#include <algorithm>
#include <fstream>
#include <nlohmann/json.hpp>
#include <iostream>

using json = nlohmann::json;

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

    // First, try to create logical connections based on recipe matching
    for (int i = 0; i < nodeCount; i++) {
        const auto* recipe = gd.getRecipe(layout.nodes[i].recipeId);
        if (!recipe) continue;

        for (const auto& output : recipe->outputs) {
            // Find a node that consumes this output
            for (int j = 0; j < nodeCount; j++) {
                if (i == j) continue;
                const auto* otherRecipe = gd.getRecipe(layout.nodes[j].recipeId);
                if (!otherRecipe) continue;

                for (const auto& input : otherRecipe->inputs) {
                    if (input.itemId == output.itemId) {
                        LogicNet net;
                        net.srcId = i;
                        net.dstId = j;
                        net.itemId = output.itemId;
                        layout.nets.push_back(net);
                        layout.nodes[i].connectedNodeIds.push_back(j);
                        layout.nodes[j].connectedNodeIds.push_back(i);
                        goto nextOutput;
                    }
                }
            }
            nextOutput:;
        }
    }

    // Add some random connections if we don't have enough
    int extraNets = std::max(0, netCount - (int)layout.nets.size());
    for (int i = 0; i < extraNets; i++) {
        int a = nodeDist(rng);
        int b = nodeDist(rng);
        if (a == b) continue;

        LogicNet net;
        net.srcId = a;
        net.dstId = b;
        net.itemId = "misc_connection";
        layout.nets.push_back(net);
        layout.nodes[a].connectedNodeIds.push_back(b);
        layout.nodes[b].connectedNodeIds.push_back(a);
    }

    return layout;
}

bool BlueprintParser::saveLayout(const Layout& layout, const std::string& path) {
    try {
        json j;
        j["nodes"] = json::array();
        for (const auto& n : layout.nodes) {
            json nodeJ;
            nodeJ["id"] = n.id;
            nodeJ["typeId"] = n.typeId;
            nodeJ["baseW"] = n.baseW;
            nodeJ["baseH"] = n.baseH;
            nodeJ["x"] = n.x;
            nodeJ["y"] = n.y;
            nodeJ["rotation"] = n.rotation;
            nodeJ["recipeId"] = n.recipeId;
            nodeJ["connectedNodeIds"] = n.connectedNodeIds;
            j["nodes"].push_back(nodeJ);
        }

        j["nets"] = json::array();
        for (const auto& net : layout.nets) {
            json netJ;
            netJ["srcId"] = net.srcId;
            netJ["dstId"] = net.dstId;
            netJ["itemId"] = net.itemId;
            j["nets"].push_back(netJ);
        }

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
        layout.nodes.clear();
        layout.nets.clear();

        for (const auto& nj : j["nodes"]) {
            FacilityNode n;
            n.id = nj["id"];
            n.typeId = nj["typeId"];
            n.baseW = nj["baseW"];
            n.baseH = nj["baseH"];
            n.x = nj["x"];
            n.y = nj["y"];
            n.rotation = nj["rotation"];
            n.recipeId = nj["recipeId"];
            n.connectedNodeIds = nj["connectedNodeIds"].get<std::vector<int>>();
            layout.nodes.push_back(n);
        }

        for (const auto& netj : j["nets"]) {
            LogicNet net;
            net.srcId = netj["srcId"];
            net.dstId = netj["dstId"];
            net.itemId = netj["itemId"];
            layout.nets.push_back(net);
        }

        return true;
    } catch (const std::exception& e) {
        std::cerr << "Failed to load layout: " << e.what() << std::endl;
        return false;
    }
}
