/** @file BlueprintParser.cpp - Facility layout serialization and mock generation logic. */
#include "core/BlueprintParser.h"
#include "optimizer/Router.h"
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <iostream>

using json = nlohmann::json;

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Port, x, y, dx, dy)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(RoutedNet, netIdx, path, success, length, bends, intersections, srcPortIdx, dstPortIdx)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(FacilityNode, id, typeId, baseW, baseH, x, y, rotation, recipeId, connectedNodeIds)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(LogicNet, srcId, dstId, itemId, srcPortIdx, dstPortIdx)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(IOLineConfig, enabled, lengths)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(BlueprintParser::LayoutStats,
                                                energy, wireLength, overlap, outOfBounds, unrouted, bends,
                                                intersections, powerPenalty, ioLinePenalty, gridWidth, gridHeight, isValid)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(BlueprintParser::OptimizerStateMetadata,
                                                hasState, currentState, currentRouting, autoBridgeNodes, hasBestValidState, bestValidState,
                                                bestValidNodes, bestValidRouting, bestValidGridWidth, bestValidGridHeight,
                                                bestValidStateIsStale, iteration, temperature, isRunning)

bool BlueprintParser::serializeLayoutToString(const Layout& layout, std::string& outJson, int indent) {
    try {
        json j;
        j["nodes"] = layout.nodes;
        j["nets"] = layout.nets;
        j["ioLines"] = layout.ioLines;
        if (layout.optimizerState.hasState || layout.optimizerState.hasBestValidState) {
            j["optimizerState"] = layout.optimizerState;
        }

        outJson = (indent >= 0) ? j.dump(indent) : j.dump();
        return true;
    } catch (const std::exception& e) {
        std::cerr << "Failed to serialize layout: " << e.what() << std::endl;
        return false;
    }
}

bool BlueprintParser::deserializeLayoutFromString(Layout& layout, const std::string& jsonText) {
    try {
        json j = json::parse(jsonText);
        layout.nodes = j.value("nodes", std::vector<FacilityNode>{});
        layout.nets = j.value("nets", std::vector<LogicNet>{});
        layout.ioLines = j.value("ioLines", IOLineConfig{});
        layout.ioLines.enabled = true;
        layout.optimizerState = j.value("optimizerState", BlueprintParser::OptimizerStateMetadata{});
        return true;
    } catch (const std::exception& e) {
        std::cerr << "Failed to load layout: " << e.what() << std::endl;
        return false;
    }
}

bool BlueprintParser::saveLayout(const Layout& layout, const std::string& path) {
    try {
        std::string serialized;
        if (!serializeLayoutToString(layout, serialized, 4)) {
            return false;
        }
        std::ofstream file(path);
        if (!file.is_open()) return false;
        file << serialized;
        return file.good();
    } catch (const std::exception& e) {
        std::cerr << "Failed to save layout: " << e.what() << std::endl;
        return false;
    }
}

bool BlueprintParser::loadLayout(Layout& layout, const std::string& path) {
    try {
        std::ifstream file(path);
        if (!file.is_open()) return false;

        std::string content((std::istreambuf_iterator<char>(file)),
                            std::istreambuf_iterator<char>());
        return deserializeLayoutFromString(layout, content);
    } catch (const std::exception& e) {
        std::cerr << "Failed to load layout: " << e.what() << std::endl;
        return false;
    }
}
