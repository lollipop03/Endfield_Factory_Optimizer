#pragma once
#include "FacilityNode.h"
#include "LogicNet.h"
#include <vector>
#include <string>

// Responsible for generating mock factory layouts and handling file Save/Load (JSON)
/** @brief Static utility for generating mock layouts and file I/O operations. */
class BlueprintParser {
public:
    /** @brief Container for a complete factory topology. */
    struct Layout {
        std::vector<FacilityNode> nodes;
        std::vector<LogicNet> nets;
    };

    /** @brief (tmp feature) Generates a randomized, recipe-valid factory layout. */
    static Layout generateMockLayout(int nodeCount, int scatterWidth = 60, int scatterHeight = 60);

    /** @brief Serializes the layout to a JSON file. */
    static bool saveLayout(const Layout& layout, const std::string& path);

    /** @brief Deserializes a layout from a JSON file. */
    static bool loadLayout(Layout& layout, const std::string& path);
};
