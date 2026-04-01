#pragma once

#include <string>

namespace CLI {

struct Arguments {
    bool headless = false;
    std::string inputFile = "layout.json";
    std::string outputFile = "optimized_layout.json";
    int iterations = 100000;
    float initialTemp = 1000.0f;
    float coolingRate = 0.9995f;
    int gridWidth = 30;
    int gridHeight = 30;
    bool showHelp = false;
    bool autoShrink = false;
    bool enableLP = false;
    bool debugOutput = false;
};

Arguments parseArguments(int argc, char* argv[]);
void printHelp();

} // namespace CLI
