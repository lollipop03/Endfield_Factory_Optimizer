/**
 * @file Arguments.cpp
 * @brief Command-line argument parsing implementation
 */

#include "cli/Arguments.h"
#include <cctype>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>

namespace CLI {

/**
 * @brief Parses command-line arguments into Arguments struct
 * @param argc Argument count
 * @param argv Argument values
 * @return Parsed arguments with defaults matching GUI for unspecified options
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
            args.inputFileSpecified = true;
        }
        else if (arg == "--output" && i + 1 < argc) {
            args.outputFile = argv[++i];
        }
        else if (arg == "--iterations" && i + 1 < argc) {
            try {
                args.iterations = std::stoi(argv[++i]);
            } catch (const std::exception&) {
                std::cerr << "WARNING: Invalid iterations value, using default\n";
            }
        }
        else if (arg == "--temp" && i + 1 < argc) {
            try {
                args.initialTemp = std::stof(argv[++i]);
            } catch (const std::exception&) {
                std::cerr << "WARNING: Invalid temperature value, using default\n";
            }
        }
        else if (arg == "--cooling" && i + 1 < argc) {
            try {
                args.coolingRate = std::stof(argv[++i]);
            } catch (const std::exception&) {
                std::cerr << "WARNING: Invalid cooling rate value, using default\n";
            }
        }
        else if (arg == "--width" && i + 1 < argc) {
            try {
                args.gridWidth = std::stoi(argv[++i]);
                args.gridWidthSpecified = true;
            } catch (const std::exception&) {
                std::cerr << "WARNING: Invalid grid width, using default\n";
            }
        }
        else if (arg == "--height" && i + 1 < argc) {
            try {
                args.gridHeight = std::stoi(argv[++i]);
                args.gridHeightSpecified = true;
            } catch (const std::exception&) {
                std::cerr << "WARNING: Invalid grid height, using default\n";
            }
        }
        else if (arg == "--strict") {
            args.strict = true; // default-on; accepted as explicit alias (last flag wins)
        }
        else if (arg == "--allow-invalid") {
            args.strict = false;
        }
        else if (arg == "--port-exit-guard" && i + 1 < argc) {
            const std::string mode = argv[++i];
            if (mode == "off" || mode == "reject" || mode == "retry") {
                args.portExitGuardMode = mode;
            } else {
                std::cerr << "WARNING: Invalid --port-exit-guard mode, using off\n";
                args.portExitGuardMode = "off";
            }
        }
        else if (arg == "--exit-aware-proposals") {
            args.enableExitAwareProposals = true;
        }
        else if (arg == "--auto-shrink") {
            args.autoShrink = true;
        }
        else if (arg == "--no-auto-shrink" || arg == "--disable-auto-shrink") {
            args.autoShrink = false;
        }
        else if (arg == "--enable-lp") {
            args.enableLP = true;
        }
        else if (arg == "--disable-lp" || arg == "--no-lp") {
            args.enableLP = false;
        }
        else if (arg == "--enable-dynamic-ports") {
            args.enableDynamicPorts = true;
        }
        else if (arg == "--disable-dynamic-ports" || arg == "--no-dynamic-ports") {
            args.enableDynamicPorts = false;
        }
        else if (arg == "--auto-pylons" || arg == "--enable-auto-pylons") {
            args.autoManagePylons = true;
        }
        else if (arg == "--no-auto-pylons" || arg == "--disable-auto-pylons") {
            args.autoManagePylons = false;
        }
        else if (arg == "--debug-output" || arg == "--debug") {
            args.debugOutput = true;
        }
        else if (arg == "--threads" && i + 1 < argc) {
            try {
                args.threads = std::stoi(argv[++i]);
                args.threadsSpecified = true;
            } catch (const std::exception&) {
                std::cerr << "WARNING: Invalid threads value, using default\n";
            }
        }
        else if (arg == "--seed" && i + 1 < argc) {
            try {
                const long long parsed = std::stoll(argv[++i]);
                if (parsed < 0 || parsed > std::numeric_limits<int>::max()) {
                    std::cerr << "WARNING: Seed out of range, using random seed\n";
                } else {
                    args.seed = static_cast<int>(parsed);
                }
            } catch (const std::exception&) {
                std::cerr << "WARNING: Invalid seed value, using random seed\n";
            }
        }
        else if (arg == "--budget-ms" && i + 1 < argc) {
            try {
                args.budgetMs = std::max(0, std::stoi(argv[++i]));
            } catch (const std::exception&) {
                std::cerr << "WARNING: Invalid budget-ms value, using 0 (unlimited)\n";
            }
        }
        else if (arg == "--north-io" && i + 1 < argc) {
            try {
                args.northIO = std::stoi(argv[++i]);
            } catch (const std::exception&) {
                std::cerr << "WARNING: Invalid north-io value, using layout JSON value\n";
                args.northIO = -1;
            }
        }
        else if (arg == "--west-io" && i + 1 < argc) {
            try {
                args.westIO = std::stoi(argv[++i]);
            } catch (const std::exception&) {
                std::cerr << "WARNING: Invalid west-io value, using layout JSON value\n";
                args.westIO = -1;
            }
        }
        else if (arg == "--region" && i + 1 < argc) {
            std::string val = argv[++i];
            std::transform(val.begin(), val.end(), val.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (val == "valley" || val == "valley_iv" || val == "valley4" || val == "domain_1") {
                args.regionOverride = static_cast<int>(RegionMode::ValleyIV);
            } else if (val == "wolong" || val == "wuling" || val == "domain_2") {
                args.regionOverride = static_cast<int>(RegionMode::Wolong);
            } else {
                std::cerr << "WARNING: Invalid region value '" << val << "', expected valley_iv or wolong\n";
            }
        }
        else if (arg == "--water-sides" && i + 1 < argc) {
            std::string val = argv[++i];
            args.waterSides = {false, false, false, false};
            args.waterSidesSpecified = true;
            std::stringstream ss(val);
            std::string token;
            while (std::getline(ss, token, ',')) {
                std::transform(token.begin(), token.end(), token.begin(),
                               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (token == "n" || token == "north") args.waterSides[IOLineConfig::WATER_N] = true;
                else if (token == "e" || token == "east") args.waterSides[IOLineConfig::WATER_E] = true;
                else if (token == "s" || token == "south") args.waterSides[IOLineConfig::WATER_S] = true;
                else if (token == "w" || token == "west") args.waterSides[IOLineConfig::WATER_W] = true;
                else if (token == "none" || token == "off" || token.empty()) { /* keep false */ }
                else std::cerr << "WARNING: Unknown water side token '" << token << "' (use N,E,S,W)\n";
            }
        }
        else {
            std::cerr << "WARNING: Unknown argument: " << arg << "\n";
        }
    }
    
    // Validate and clamp all values to shared GUI/CLI safe ranges
    args.validate();
    
    return args;
}

void printHelp() {
    using namespace OptimizerHelpers::Defaults;
    std::cout << "Endfield Factory Optimizer\n\n";
    std::cout << "Usage:\n";
    std::cout << "  Endfield_Factory_Optimizer [OPTIONS]\n\n";
    std::cout << "Options:\n";
    std::cout << "  --headless                Run optimization without GUI\n";
    std::cout << "  --input FILE              Input layout file (default: layout.json)\n";
    std::cout << "  --output FILE             Output layout file (default: optimized_layout.json)\n";
    std::cout << "  --iterations N            Max SA iterations (default: 0 = cool to min temp, MT-SA cap: "
              << DEFAULT_MT_MAX_ITERATIONS << ")\n";
    std::cout << "  --temp T                  Initial temperature [" << MIN_INITIAL_TEMP << ".." << MAX_INITIAL_TEMP
              << "] (default: " << INITIAL_TEMP << ")\n";
    std::cout << "  --cooling RATE            Cooling rate [" << MIN_COOLING_RATE << ".." << MAX_COOLING_RATE
              << "] (default: " << COOLING_RATE << ")\n";
    std::cout << "  --width W                 Grid width (default: " << GRID_WIDTH << ")\n";
    std::cout << "  --height H                Grid height (default: " << GRID_HEIGHT << ")\n";
    std::cout << "  --strict                  Refuse to save a layout that violates a hard constraint (default; exit 2)\n";
    std::cout << "  --allow-invalid           Allow saving an invalid layout with exit 0 (opt-out)\n";
    std::cout << "  --port-exit-guard MODE    Pre-routing placement exit guard: off|reject|retry (default: off)\n";
    std::cout << "  --exit-aware-proposals    Bias MOVE/ROTATE proposals toward overlap-free open-exit poses (default: off)\n";
    std::cout << "  --auto-shrink             Enable automatic grid shrinking (default)\n";
    std::cout << "  --no-auto-shrink          Disable automatic grid shrinking\n";
    std::cout << "  --enable-lp               Enable LP compaction during and after SA (default)\n";
    std::cout << "  --disable-lp              Disable LP compaction\n";
    std::cout << "  --enable-dynamic-ports    Enable dynamic port routing (default)\n";
    std::cout << "  --disable-dynamic-ports   Disable dynamic port routing\n";
    std::cout << "  --auto-pylons             Auto-add pylons on starvation and prune excess on compaction\n";
    std::cout << "  --no-auto-pylons          Keep user pylon count fixed (default)\n";
    std::cout << "  --threads N               Use MT-SA with N threads (default: 0 = ST-SA in headless; GUI default: "
              << DEFAULT_GUI_THREADS << ")\n";
    std::cout << "  --seed N                  Deterministic ST-SA seed / MT worker base seed (default: random)\n";
    std::cout << "  --budget-ms N             In-engine wall-clock SA budget in ms (default: 0 = unlimited)\n";
    std::cout << "  --north-io N              Set North IO line length [" << MIN_IO_LENGTH << ".." << MAX_IO_LENGTH
              << "] (overrides JSON)\n";
    std::cout << "  --west-io N               Set West IO line length [" << MIN_IO_LENGTH << ".." << MAX_IO_LENGTH
              << "] (overrides JSON)\n";
    std::cout << "  --region MODE             Region mode: valley_iv or wolong (overrides JSON)\n";
    std::cout << "  --water-sides SIDES       Wolong exterior water sides, comma-separated N,E,S,W or none\n";
    std::cout << "  --debug-output, --debug   Enable DEBUG_OUTPUT logs to stderr\n";
    std::cout << "  --help, -h                Show this help message\n\n";
    std::cout << "Examples:\n";
    std::cout << "  # GUI mode (default)\n";
    std::cout << "  ./Endfield_Factory_Optimizer\n\n";
    std::cout << "  # Headless optimization (uses GUI defaults)\n";
    std::cout << "  ./Endfield_Factory_Optimizer --headless --input layout.json --output result.json\n\n";
    std::cout << "  # Custom optimization parameters\n";
    std::cout << "  ./Endfield_Factory_Optimizer --headless --threads 4 --temp 60 --cooling 0.99985\n";
}

} // namespace CLI
