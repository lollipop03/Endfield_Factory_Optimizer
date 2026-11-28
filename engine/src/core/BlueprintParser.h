/**
 * @file BlueprintParser.h
 * @brief JSON serialization and deserialization for factory layouts and optimizer metadata.
 */
#pragma once
#include "core/FacilityNode.h"
#include "core/LogicNet.h"
#include "core/IOLineConfig.h"
#include <vector>
#include <string>
#include <cstdint>

struct RoutedNet;

// Responsible for generating mock factory layouts and handling file Save/Load (JSON)
/** @brief Static utility for generating mock layouts and file I/O operations. */
class BlueprintParser {
public:
    /** @brief Metric snapshot used for current/best-valid optimizer states. */
    struct LayoutStats {
        int64_t energy = 0;
        int wireLength = 0;
        int overlap = 0;
        int outOfBounds = 0;
        int unrouted = 0;
        int bends = 0;
        int intersections = 0;
        int powerPenalty = 0;
        int ioLinePenalty = 0;
        int gridWidth = -1;
        int gridHeight = -1;
        bool isValid = false;
    };

    /** @brief Optional optimizer runtime metadata serialized with layout JSON. */
    struct OptimizerStateMetadata {
        bool hasState = false;
        LayoutStats currentState;
        std::vector<RoutedNet> currentRouting;
        // Legacy field retained for backward compatibility with older saved layouts.
        // New exports keep this empty (no auto-generated bridge markers).
        std::vector<FacilityNode> autoBridgeNodes;
        bool hasBestValidState = false;
        LayoutStats bestValidState;
        std::vector<FacilityNode> bestValidNodes;
        std::vector<RoutedNet> bestValidRouting;
        int bestValidGridWidth = -1;
        int bestValidGridHeight = -1;
        bool bestValidStateIsStale = false;
        int iteration = 0;
        float temperature = 0.0f;
        bool isRunning = false;
    };

    /** @brief Container for a complete factory topology. */
    struct Layout {
        std::vector<FacilityNode> nodes;
        std::vector<LogicNet> nets;
        IOLineConfig ioLines;
        OptimizerStateMetadata optimizerState;
    };

    /** @brief Serializes the layout to a JSON string. */
    [[nodiscard]] static bool serializeLayoutToString(const Layout& layout, std::string& outJson, int indent = 4);

    /** @brief Deserializes a layout from a JSON string. */
    [[nodiscard]] static bool deserializeLayoutFromString(Layout& layout, const std::string& jsonText);

    /** @brief Serializes the layout to a JSON file. */
    static bool saveLayout(const Layout& layout, const std::string& path);

    /** @brief Deserializes a layout from a JSON file. */
    static bool loadLayout(Layout& layout, const std::string& path);
};
