/** @file BlueprintParser.cpp - Facility layout JSON serialization and deserialization. */
#include "core/BlueprintParser.h"
#include "core/GameData.h"
#include "optimizer/Router.h"
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <iostream>
#include <unordered_map>

using json = nlohmann::json;

NLOHMANN_JSON_SERIALIZE_ENUM(RegionMode, {
    {RegionMode::ValleyIV, "valley_iv"},
    {RegionMode::Wolong, "wolong"},
})

NLOHMANN_JSON_SERIALIZE_ENUM(TransportKind, {
    {TransportKind::Conveyor, "conveyor"},
    {TransportKind::Pipe, "pipe"},
    {TransportKind::UndergroundConduit, "conduit"},
})

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Port, x, y, dx, dy, kind)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(RoutedNet, netIdx, path, success, length, bends, intersections, srcPortIdx, dstPortIdx, transport)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FacilityNode, id, typeId, baseW, baseH, x, y, rotation, recipeId, connectedNodeIds, pinned)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(LogicNet, srcId, dstId, itemId, srcPortIdx, dstPortIdx, transport)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(IOLineConfig, region, enabled, lengths, waterSides, maxBusPorts, maxBusSections)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(BlueprintParser::LayoutStats,
                                                energy, wireLength, overlap, outOfBounds, unrouted, bends,
                                                intersections, powerPenalty, ioLinePenalty, gridWidth, gridHeight, isValid)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(BlueprintParser::OptimizerStateMetadata,
                                                hasState, currentState, currentRouting, autoBridgeNodes, hasBestValidState, bestValidState,
                                                bestValidNodes, bestValidNets, bestValidRouting, bestValidGridWidth, bestValidGridHeight,
                                                bestValidStateIsStale, iteration, temperature, isRunning)

namespace {

void inferMissingNetTransports(BlueprintParser::Layout& layout, const json& root) {
    if (!root.contains("nets") || !root["nets"].is_array()) return;

    std::unordered_map<int, const FacilityNode*> nodeById;
    nodeById.reserve(layout.nodes.size() * 2 + 1);
    for (const auto& n : layout.nodes) {
        nodeById[n.id] = &n;
    }

    const auto& rawNets = root["nets"];
    const auto& gd = GameData::instance();
    for (size_t i = 0; i < layout.nets.size() && i < rawNets.size(); ++i) {
        if (rawNets[i].is_object() && rawNets[i].contains("transport")) continue;

        auto& net = layout.nets[i];
        auto itSrc = nodeById.find(net.srcId);
        auto itDst = nodeById.find(net.dstId);
        const FacilityNode* src = (itSrc != nodeById.end()) ? itSrc->second : nullptr;
        const FacilityNode* dst = (itDst != nodeById.end()) ? itDst->second : nullptr;

        if (src && net.srcPortIdx >= 0) {
            const auto outs = src->getLocalOutputs();
            if (net.srcPortIdx < static_cast<int>(outs.size())) {
                net.transport = outs[net.srcPortIdx].kind;
                continue;
            }
        }
        if (dst && net.dstPortIdx >= 0) {
            const auto ins = dst->getLocalInputs();
            if (net.dstPortIdx < static_cast<int>(ins.size())) {
                net.transport = ins[net.dstPortIdx].kind;
                continue;
            }
        }
        if (gd.isPipedItem(net.itemId)) {
            net.transport = TransportKind::Pipe;
            continue;
        }
        if (src && dst && canPairConduits(src->typeId, dst->typeId)) {
            net.transport = TransportKind::UndergroundConduit;
            continue;
        }
        if (src && dst) {
            const auto* srcFt = gd.getFacilityType(src->typeId);
            const auto* dstFt = gd.getFacilityType(dst->typeId);
            if (srcFt && dstFt &&
                srcFt->conveyorOutputPorts.empty() && !srcFt->waterPipeOutputPorts.empty() &&
                !dstFt->waterPipeInputPorts.empty()) {
                net.transport = TransportKind::Pipe;
            }
        }
    }
}

void inferMissingRegionConfig(BlueprintParser::Layout& layout, const json& root) {
    const bool hasExplicitRegion = root.contains("ioLines") && root["ioLines"].is_object() &&
                                   root["ioLines"].contains("region");
    if (hasExplicitRegion) return;
    if (layout.ioLines.northLength() > 0 || layout.ioLines.westLength() > 0) return;

    const auto& gd = GameData::instance();
    for (const auto& n : layout.nodes) {
        if (!gd.isAllowedInRegion(n.typeId, RegionMode::ValleyIV)) {
            layout.ioLines.region = RegionMode::Wolong;
            return;
        }
    }
}

} // namespace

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
        inferMissingNetTransports(layout, j);
        layout.ioLines = j.value("ioLines", IOLineConfig{});
        layout.ioLines.enabled = true;
        inferMissingRegionConfig(layout, j);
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
