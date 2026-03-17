#pragma once
#include "FacilityNode.h"
#include "LogicNet.h"
#include <vector>
#include <utility>
#include <string>

// Responsible for generating mock factory layouts and handling file Save/Load (JSON)
class BlueprintParser {
public:
    struct Layout {
        std::vector<FacilityNode> nodes;
        std::vector<LogicNet> nets;
    };

    // Generates a mock factory layout with recipe-aware logical connections.
    // Used primarily for testing and demonstration.
    static Layout generateMockLayout(int nodeCount, int scatterWidth = 60, int scatterHeight = 60);

    // Persists the current layout (nodes and connections) to a JSON file.
    static bool saveLayout(const Layout& layout, const std::string& path);

    // Loads a factory layout from a JSON file. Returns true if successful.
    static bool loadLayout(Layout& layout, const std::string& path);
};
