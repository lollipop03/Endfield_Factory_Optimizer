/**
 * @file Arguments.h
 * @brief Command-line argument parsing, validation, and help declarations.
 */
#pragma once

#include "optimizer/StateHelpers.h"
#include <algorithm>
#include <string>

namespace CLI {

/**
 * @brief Container for all command-line arguments and options.
 * 
 * Represents the parsed and validated configuration for both GUI
 * and headless operation modes, using the canonical GUI defaults
 * from OptimizerHelpers::Defaults.
 */
struct Arguments {
    // Operation mode
    bool headless = false;
    bool showHelp = false;
    
    // File paths
    std::string inputFile = "layout.json";
    bool inputFileSpecified = false;
    std::string outputFile = "optimized_layout.json";
    
    // Optimization parameters (defaults match GUI via OptimizerHelpers::Defaults)
    int iterations = OptimizerHelpers::Defaults::DEFAULT_ITERATIONS; // 0 = cool to minTemperature
    float initialTemp = OptimizerHelpers::Defaults::INITIAL_TEMP;
    float coolingRate = OptimizerHelpers::Defaults::COOLING_RATE;
    
    // Grid configuration
    int gridWidth = OptimizerHelpers::Defaults::GRID_WIDTH;
    int gridHeight = OptimizerHelpers::Defaults::GRID_HEIGHT;
    bool gridWidthSpecified = false;
    bool gridHeightSpecified = false;
    
    // Feature flags (defaults match GUI)
    bool autoShrink = OptimizerHelpers::Defaults::AUTO_SHRINK;
    bool enableLP = OptimizerHelpers::Defaults::ENABLE_LP;
    bool enableDynamicPorts = OptimizerHelpers::Defaults::ENABLE_DYNAMIC_PORTS;
    bool autoManagePylons = OptimizerHelpers::Defaults::AUTO_MANAGE_PYLONS;
    bool debugOutput = false;
    bool strict = true; // default-on; --allow-invalid opts out
    std::string portExitGuardMode = "off"; // off | reject | retry
    bool enableExitAwareProposals = false;
    
    // MT-SA configuration
    int threads = 0;  // 0 = single-SA in headless mode, >0 = MT-SA with N threads
    bool threadsSpecified = false;
    int seed = -1;    // -1 = random; >=0 = deterministic ST-SA seed / MT worker base seed
    int budgetMs = 0; // 0 = unlimited; >0 = in-engine wall-clock SA budget (ms)
    
    // IO Line & Region configuration (overrides JSON)
    int northIO = -1;        // -1: use JSON, >=0: length [0..80]
    int westIO = -1;         // -1: use JSON, >=0: length [0..80]
    int regionOverride = -1; // -1: use JSON, 0: valley_iv, 1: wolong
    bool waterSidesSpecified = false;
    std::array<bool, 4> waterSides = {false, false, false, false}; // [N, E, S, W]
    
    static constexpr int MIN_ITERATIONS = OptimizerHelpers::Defaults::MIN_EXPLICIT_ITERATIONS;
    static constexpr int MAX_ITERATIONS = OptimizerHelpers::Defaults::MAX_EXPLICIT_ITERATIONS;
    static constexpr float MIN_TEMP = OptimizerHelpers::Defaults::MIN_INITIAL_TEMP;
    static constexpr float MAX_TEMP = OptimizerHelpers::Defaults::MAX_INITIAL_TEMP;
    static constexpr float MIN_COOLING = OptimizerHelpers::Defaults::MIN_COOLING_RATE;
    static constexpr float MAX_COOLING = OptimizerHelpers::Defaults::MAX_COOLING_RATE;
    
    /**
     * @brief Validates and clamps all arguments to the shared GUI/CLI ranges.
     */
    void validate() {
        if (iterations <= 0) {
            iterations = OptimizerHelpers::Defaults::DEFAULT_ITERATIONS;
        } else {
            iterations = std::clamp(iterations, MIN_ITERATIONS, MAX_ITERATIONS);
        }
        initialTemp = std::clamp(initialTemp, MIN_TEMP, MAX_TEMP);
        coolingRate = std::clamp(coolingRate, MIN_COOLING, MAX_COOLING);
        gridWidth = std::clamp(gridWidth, FixedOutlineGrid::MIN_DIMENSION, FixedOutlineGrid::MAX_DIMENSION);
        gridHeight = std::clamp(gridHeight, FixedOutlineGrid::MIN_DIMENSION, FixedOutlineGrid::MAX_DIMENSION);
        threads = std::max(0, threads);
        budgetMs = std::max(0, budgetMs);
        if (northIO >= 0) {
            northIO = std::clamp(northIO,
                                 OptimizerHelpers::Defaults::MIN_IO_LENGTH,
                                 OptimizerHelpers::Defaults::MAX_IO_LENGTH);
        }
        if (westIO >= 0) {
            westIO = std::clamp(westIO,
                                OptimizerHelpers::Defaults::MIN_IO_LENGTH,
                                OptimizerHelpers::Defaults::MAX_IO_LENGTH);
        }
    }
};

/**
 * @brief Parses command-line arguments into an Arguments structure.
 * @param argc Argument count from main()
 * @param argv Argument vector from main()
 * @return Parsed and validated arguments
 */
Arguments parseArguments(int argc, char* argv[]);

/**
 * @brief Prints usage information to stdout.
 */
void printHelp();

} // namespace CLI
