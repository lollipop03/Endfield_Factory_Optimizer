#pragma once

#include <string>
#include <algorithm>

namespace CLI {

/**
 * @brief Container for all command-line arguments and options.
 * 
 * Represents the parsed and validated configuration for both GUI
 * and headless operation modes.
 */
struct Arguments {
    // Operation mode
    bool headless = false;
    bool showHelp = false;
    
    // File paths
    std::string inputFile = "layout.json";
    std::string outputFile = "optimized_layout.json";
    
    // Optimization parameters
    int iterations = 100000;
    float initialTemp = 1000.0f;
    float coolingRate = 0.9995f;
    
    // Grid configuration
    int gridWidth = 30;
    int gridHeight = 30;
    
    // Feature flags
    bool autoShrink = false;
    bool enableLP = false;
    bool debugOutput = false;
    
    // MT-SA configuration
    int threads = 0;  // 0 = single-SA, >0 = MT-SA with N threads
    
    // IO Line configuration (overrides JSON)
    int ioOverride = -1; // -1: use JSON, 0: disable, 1: enable
    int northIO = -1;    // -1: use JSON, >=0: length
    int westIO = -1;     // -1: use JSON, >=0: length
    
    /// Minimum allowed iterations (prevents instant termination)
    static constexpr int MIN_ITERATIONS = 100;
    /// Maximum reasonable iterations (prevents extreme runtimes)
    static constexpr int MAX_ITERATIONS = 100000000;
    
    /// Minimum allowed temperature
    static constexpr float MIN_TEMP = 0.001f;
    /// Maximum reasonable temperature
    static constexpr float MAX_TEMP = 100000.0f;
    
    /// Minimum cooling rate (prevents instant cooling)
    static constexpr float MIN_COOLING = 0.9f;
    /// Maximum cooling rate (must be < 1.0 for convergence)
    static constexpr float MAX_COOLING = 0.9999f;
    
    /**
     * @brief Validates and clamps all arguments to safe ranges.
     * 
     * Ensures iterations, temperature, cooling rate, and grid dimensions
     * are within reasonable bounds. Invalid values are corrected and
     * warnings may be printed.
     */
    void validate() {
        iterations = std::clamp(iterations, MIN_ITERATIONS, MAX_ITERATIONS);
        initialTemp = std::clamp(initialTemp, MIN_TEMP, MAX_TEMP);
        coolingRate = std::clamp(coolingRate, MIN_COOLING, MAX_COOLING);
        gridWidth = std::max(1, gridWidth);
        gridHeight = std::max(1, gridHeight);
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
