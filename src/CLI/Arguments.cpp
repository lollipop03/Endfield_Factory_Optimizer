/**
 * @file Arguments.cpp
 * @brief Command-line argument parsing implementation
 */

#include "Arguments.h"
#include <iostream>
#include <string>

namespace CLI {

/**
 * @brief Parses command-line arguments into Arguments struct
 * @param argc Argument count
 * @param argv Argument values
 * @return Parsed arguments with defaults for unspecified options
 */
Arguments parseArguments(int argc, char* argv[]) {
    Arguments args;
    
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        
        if (arg == "--help" || arg == "-h") {
            args.showHelp = true;
        }
        else if (arg == "--headless") {
            args.headless = true;
        }
        else if (arg == "--input" && i + 1 < argc) {
            args.inputFile = argv[++i];
        }
        else if (arg == "--output" && i + 1 < argc) {
            args.outputFile = argv[++i];
        }
        else if (arg == "--iterations" && i + 1 < argc) {
            try {
                args.iterations = std::stoi(argv[++i]);
            } catch (const std::exception& e) {
                std::cerr << "WARNING: Invalid iterations value, using default\n";
            }
        }
        else if (arg == "--temp" && i + 1 < argc) {
            try {
                args.initialTemp = std::stof(argv[++i]);
            } catch (const std::exception& e) {
                std::cerr << "WARNING: Invalid temperature value, using default\n";
            }
        }
        else if (arg == "--cooling" && i + 1 < argc) {
            try {
                args.coolingRate = std::stof(argv[++i]);
            } catch (const std::exception& e) {
                std::cerr << "WARNING: Invalid cooling rate value, using default\n";
            }
        }
        else if (arg == "--width" && i + 1 < argc) {
            try {
                args.gridWidth = std::stoi(argv[++i]);
            } catch (const std::exception& e) {
                std::cerr << "WARNING: Invalid grid width, using default\n";
            }
        }
        else if (arg == "--height" && i + 1 < argc) {
            try {
                args.gridHeight = std::stoi(argv[++i]);
            } catch (const std::exception& e) {
                std::cerr << "WARNING: Invalid grid height, using default\n";
            }
        }
        else if (arg == "--auto-shrink") {
            args.autoShrink = true;
        }
        else if (arg == "--enable-lp") {
            args.enableLP = true;
        }
        else if (arg == "--debug-output" || arg == "--debug") {
            args.debugOutput = true;
        }
        else if (arg == "--threads" && i + 1 < argc) {
            try {
                args.threads = std::stoi(argv[++i]);
            } catch (const std::exception& e) {
                std::cerr << "WARNING: Invalid threads value, using default\n";
            }
        }
        else if (arg == "--enable-io") {
            args.ioOverride = 1;
        }
        else if (arg == "--disable-io") {
            args.ioOverride = 0;
        }
        else if (arg == "--north-io" && i + 1 < argc) {
            try {
                args.northIO = std::stoi(argv[++i]);
            } catch (const std::exception& e) {
                std::cerr << "WARNING: Invalid north-io value, using capped value\n";
                args.northIO = std::max(0, std::min(args.northIO, 80));
            }
        }
        else if (arg == "--west-io" && i + 1 < argc) {
            try {
                args.westIO = std::stoi(argv[++i]);
            } catch (const std::exception& e) {
                std::cerr << "WARNING: Invalid west-io value, using capped value\n";
                args.westIO = std::max(0, std::min(args.westIO, 80));
            }
        }
        else {
            std::cerr << "WARNING: Unknown argument: " << arg << "\n";
        }
    }
    
    // Validate and clamp all values to safe ranges
    args.validate();
    
    return args;
}

void printHelp() {
    std::cout << "Endfield Factory Optimizer\n\n";
    std::cout << "Usage:\n";
    std::cout << "  Endfield_Factory_Optimizer [OPTIONS]\n\n";
    std::cout << "Options:\n";
    std::cout << "  --headless              Run optimization without GUI\n";
    std::cout << "  --input FILE            Input layout file (default: layout.json)\n";
    std::cout << "  --output FILE           Output layout file (default: optimized_layout.json)\n";
    std::cout << "  --iterations N          Number of SA iterations (default: 100000)\n";
    std::cout << "  --temp T                Initial temperature (default: 1000.0)\n";
    std::cout << "  --cooling RATE          Cooling rate (default: 0.9995)\n";
    std::cout << "  --width W               Grid width (default: 30)\n";
    std::cout << "  --height H              Grid height (default: 30)\n";
    std::cout << "  --auto-shrink           Enable automatic grid shrinking\n";
    std::cout << "  --enable-lp             Enable LP compaction after SA\n";
    std::cout << "  --threads N             Use MT-SA with N threads (default: 0 = single-SA)\n";
    std::cout << "  --enable-io             Kept for compatibility (IO constraints are always enabled)\n";
    std::cout << "  --disable-io            Deprecated/ignored (IO constraints are always enabled)\n";
    std::cout << "  --north-io N            Set North IO line length (overrides JSON)\n";
    std::cout << "  --west-io N             Set West IO line length (overrides JSON)\n";
    std::cout << "  --debug-output, --debug Enable DEBUG_OUTPUT logs to stderr\n";
    std::cout << "  --help, -h              Show this help message\n\n";
    std::cout << "Examples:\n";
    std::cout << "  # GUI mode (default)\n";
    std::cout << "  ./Endfield_Factory_Optimizer\n\n";
    std::cout << "  # Headless optimization\n";
    std::cout << "  ./Endfield_Factory_Optimizer --headless --input layout.json --output result.json\n\n";
    std::cout << "  # Custom optimization parameters\n";
    std::cout << "  ./Endfield_Factory_Optimizer --headless --iterations 500000 --temp 2000\n";
}

} // namespace CLI
