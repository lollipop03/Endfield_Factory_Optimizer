#include "Core/GameData.h"
#include "Core/BlueprintParser.h"
#include "Core/Debug.h"
#include "Optimizer/FixedOutlineGrid.h"
#include "Optimizer/CompactorSA.h"
#include "Optimizer/CompactorLP.h"
#include "Optimizer/Router.h"
#include "GUI/AppWindow.h"
#include "GUI/ImGuiLayer.h"
#include "Optimizer/CompactorMT.h"

#include "raylib.h"
#include "imgui.h"
#include "rlImGui.h"
#include <thread>
#include <algorithm>
#include <string>
#include <cstring>
#include <iostream>

static BlueprintParser::LayoutStats makeStatsFromState(const CompactorSA::LayoutState& state) {
    BlueprintParser::LayoutStats stats;
    stats.energy = state.energy;
    stats.wireLength = state.curWireLen;
    stats.overlap = state.curOverlap;
    stats.outOfBounds = state.curOOB;
    stats.unrouted = state.curUnrouted;
    stats.bends = state.curBends;
    stats.intersections = state.curIntersections;
    stats.powerPenalty = state.curPowerPenalty;
    stats.gridWidth = state.gridW;
    stats.gridHeight = state.gridH;
    stats.isValid = (state.curOverlap == 0 && state.curOOB == 0 &&
                     state.curUnrouted == 0 && state.curPowerPenalty == 0);
    return stats;
}

static int calcOverlapAreaForNodes(const std::vector<FacilityNode>& nodes) {
    int total = 0;
    for (size_t i = 0; i < nodes.size(); ++i) {
        for (size_t j = i + 1; j < nodes.size(); ++j) {
            total += nodes[i].overlapArea(nodes[j]);
        }
    }
    return total;
}

static bool reconcileBestValidState(CompactorSA& sa,
                                    FixedOutlineGrid& grid,
                                    const std::vector<LogicNet>& nets,
                                    bool enableDynamicPorts) {
    if (sa.bestState.nodes.empty()) {
        return false;
    }

    const int bestW = sa.bestGridWidth > 0 ? sa.bestGridWidth : grid.width;
    const int bestH = sa.bestGridHeight > 0 ? sa.bestGridHeight : grid.height;

    auto bestRoutes = Router::routeAll(sa.bestState.nodes, nets, bestW, bestH,
                                       sa.config.zeta, sa.config.eta, enableDynamicPorts);

    int unrouted = 0;
    int bends = 0;
    int intersections = 0;
    for (const auto& r : bestRoutes) {
        if (!r.success) {
            unrouted++;
        } else {
            bends += r.bends;
            intersections += r.intersections;
        }
    }

    const int overlap = calcOverlapAreaForNodes(sa.bestState.nodes);

    const int prevW = grid.width;
    const int prevH = grid.height;
    grid.width = bestW;
    grid.height = bestH;
    const int oob = grid.calcOutOfBoundsPenalty(sa.bestState.nodes);
    grid.width = prevW;
    grid.height = prevH;

    const int wireLen = sa.calcWireLength(sa.bestState.nodes);
    const int power = sa.calcPowerPenalty(sa.bestState.nodes);
    const int64_t energy = (int64_t)sa.config.alpha * wireLen +
                           (int64_t)sa.config.beta * overlap +
                           (int64_t)sa.config.gamma * oob +
                           (int64_t)sa.config.epsilon * unrouted +
                           (int64_t)sa.config.zeta * bends +
                           (int64_t)sa.config.eta * intersections +
                           (int64_t)sa.config.theta * power;

    sa.bestState.curWireLen = wireLen;
    sa.bestState.curOverlap = overlap;
    sa.bestState.curOOB = oob;
    sa.bestState.curUnrouted = unrouted;
    sa.bestState.curBends = bends;
    sa.bestState.curIntersections = intersections;
    sa.bestState.curPowerPenalty = power;
    sa.bestState.gridW = bestW;
    sa.bestState.gridH = bestH;
    sa.bestState.energy = energy;
    sa.bestGridWidth = bestW;
    sa.bestGridHeight = bestH;

    const bool valid = (overlap == 0 && oob == 0 && unrouted == 0 && power == 0);
    sa.bestStateIsStale = !valid;
    return valid;
}

static void ensureBestValidState(CompactorSA& sa,
                                 FixedOutlineGrid& grid,
                                 const std::vector<LogicNet>& nets,
                                 bool enableDynamicPorts) {
    if (sa.bestState.nodes.empty()) {
        return;
    }
    const bool valid = reconcileBestValidState(sa, grid, nets, enableDynamicPorts);
    if (!valid) {
        sa.bestState.clear();
        sa.bestGridWidth = -1;
        sa.bestGridHeight = -1;
        sa.bestStateIsStale = false;
    }
}

static BlueprintParser::OptimizerStateMetadata makeOptimizerStateMetadata(const CompactorSA& sa) {
    BlueprintParser::OptimizerStateMetadata meta;
    meta.hasState = true;
    meta.currentState = makeStatsFromState(sa.currentState);
    const bool bestLooksValid =
        !sa.bestState.nodes.empty() &&
        !sa.bestStateIsStale &&
        sa.bestState.curOverlap == 0 &&
        sa.bestState.curOOB == 0 &&
        sa.bestState.curUnrouted == 0 &&
        sa.bestState.curPowerPenalty == 0;
    meta.hasBestValidState = bestLooksValid;
    if (bestLooksValid) {
        meta.bestValidState = makeStatsFromState(sa.bestState);
        meta.bestValidNodes = sa.bestState.nodes;
        meta.bestValidGridWidth = sa.bestGridWidth;
        meta.bestValidGridHeight = sa.bestGridHeight;
    }
    meta.bestValidStateIsStale = sa.bestStateIsStale;
    meta.iteration = sa.iterationCount.load();
    meta.temperature = sa.temperature;
    meta.isRunning = sa.isRunning;
    return meta;
}

// Command-line argument structure
struct CLIArgs {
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
    bool noDebugOutput = false;
};

// Parse command-line arguments
CLIArgs parseCLIArgs(int argc, char* argv[]) {
    CLIArgs args;
    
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
            args.iterations = std::stoi(argv[++i]);
        }
        else if (arg == "--temp" && i + 1 < argc) {
            args.initialTemp = std::stof(argv[++i]);
        }
        else if (arg == "--cooling" && i + 1 < argc) {
            args.coolingRate = std::stof(argv[++i]);
        }
        else if (arg == "--width" && i + 1 < argc) {
            args.gridWidth = std::stoi(argv[++i]);
        }
        else if (arg == "--height" && i + 1 < argc) {
            args.gridHeight = std::stoi(argv[++i]);
        }
        else if (arg == "--auto-shrink") {
            args.autoShrink = true;
        }
        else if (arg == "--enable-lp") {
            args.enableLP = true;
        }
        else if (arg == "--no-debug-output") {
            args.noDebugOutput = true;
        }
    }
    
    return args;
}

// Display usage information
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
    std::cout << "  --no-debug-output       Disable DEBUG_OUTPUT logs to stderr at runtime\n";
    std::cout << "  --help, -h              Show this help message\n\n";
    std::cout << "Examples:\n";
    std::cout << "  # GUI mode (default)\n";
    std::cout << "  ./Endfield_Factory_Optimizer\n\n";
    std::cout << "  # Headless optimization\n";
    std::cout << "  ./Endfield_Factory_Optimizer --headless --input layout.json --output result.json\n\n";
    std::cout << "  # Custom optimization parameters\n";
    std::cout << "  ./Endfield_Factory_Optimizer --headless --iterations 500000 --temp 2000\n";
}

static bool processConnectionRequest(std::vector<FacilityNode>& nodes, std::vector<LogicNet>& nets, AppWindow::ConnectRequest& req) {
    if (!req.active()) return false;

    int sIdx = req.srcNodeIdx;
    int dIdx = req.dstNodeIdx;
    int sPort = req.srcPortIdx;
    int dPort = req.dstPortIdx;
    req.clear();

    if (sIdx >= 0 && sIdx < (int)nodes.size() && dIdx >= 0 && dIdx < (int)nodes.size() && sIdx != dIdx) {
        int sId = nodes[sIdx].id;
        int dId = nodes[dIdx].id;
        bool exists = false;
        for (const auto& net : nets) {
            if (net.srcId == sId && net.dstId == dId && net.srcPortIdx == sPort && net.dstPortIdx == dPort) { 
                exists = true; 
                break; 
            }
        }
        if (!exists) {
            LogicNet newNet;
            newNet.srcId = sId;
            newNet.dstId = dId;
            newNet.srcPortIdx = sPort;
            newNet.dstPortIdx = dPort;
            newNet.itemId = "manual_link";
            
            const auto* srcRecipe = GameData::instance().getRecipe(nodes[sIdx].recipeId);
            const auto* dstRecipe = GameData::instance().getRecipe(nodes[dIdx].recipeId);
            if (srcRecipe && dstRecipe) {
                for (const auto& out : srcRecipe->outputs) {
                    bool found = false;
                    for (const auto& in : dstRecipe->inputs) {
                        if (in.itemId == out.itemId) {
                            newNet.itemId = out.itemId;
                            found = true; break;
                        }
                    }
                    if (found) break;
                }
            }
            
            nets.push_back(newNet);
            nodes[sIdx].connectedNodeIds.push_back(dId);
            nodes[dIdx].connectedNodeIds.push_back(sId);
            return true;
        }
    }
    return false;
}

static bool processDeleteRequest(std::vector<FacilityNode>& nodes, std::vector<LogicNet>& nets, AppWindow::DeleteRequest& req) {
    if (!req.active()) return false;

    int nIdx = req.nodeIdx;
    int pIdx = req.portIdx;
    bool isOut = req.isOutput;
    req.clear();

    if (nIdx >= 0 && nIdx < (int)nodes.size()) {
        int facId = nodes[nIdx].id;
        std::vector<LogicNet> toDelete;
        
        auto it = std::remove_if(nets.begin(), nets.end(), [&](const LogicNet& net) {
            bool match = isOut ? (net.srcId == facId && net.srcPortIdx == pIdx) 
                               : (net.dstId == facId && net.dstPortIdx == pIdx);
            if (match) toDelete.push_back(net);
            return match;
        });
        
        if (it != nets.end()) {
            nets.erase(it, nets.end());
            for (const auto& dnet : toDelete) {
                for (auto& node : nodes) {
                    if (node.id == dnet.srcId) {
                        auto rit = std::find(node.connectedNodeIds.begin(), node.connectedNodeIds.end(), dnet.dstId);
                        if (rit != node.connectedNodeIds.end()) node.connectedNodeIds.erase(rit);
                    }
                    if (node.id == dnet.dstId) {
                        auto rit = std::find(node.connectedNodeIds.begin(), node.connectedNodeIds.end(), dnet.srcId);
                        if (rit != node.connectedNodeIds.end()) node.connectedNodeIds.erase(rit);
                    }
                }
            }
            return true;
        }
    }
    return false;
}

static bool processRotateRequest(std::vector<FacilityNode>& nodes, AppWindow::RotateRequest& req) {
    if (!req.active()) return false;

    int nIdx = req.nodeIdx;
    req.clear();

    if (nIdx >= 0 && nIdx < (int)nodes.size()) {
        nodes[nIdx].rotation = (nodes[nIdx].rotation + 90) % 360;
        nodes[nIdx].invalidatePortCache();
        return true;
    }
    return false;
}

// Headless optimization function (no GUI)
int runHeadless(const CLIArgs& args) {
    std::cout << "=== Endfield Factory Optimizer - Headless Mode ===\n";
    std::cout << "Input:  " << args.inputFile << "\n";
    std::cout << "Output: " << args.outputFile << "\n";
    std::cout << "Grid:   " << args.gridWidth << "x" << args.gridHeight << "\n";
    std::cout << "Iterations: " << args.iterations << "\n";
    std::cout << "Temperature: " << args.initialTemp << " (cooling: " << args.coolingRate << ")\n";
    std::cout << "Auto-shrink: " << (args.autoShrink ? "enabled" : "disabled") << "\n";
    std::cout << "LP compaction: " << (args.enableLP ? "enabled" : "disabled") << "\n";
    std::cout << "\nLoading layout...\n";
    
    // Load input layout
    BlueprintParser::Layout layout;
    if (!BlueprintParser::loadLayout(layout, args.inputFile)) {
        std::cerr << "Error: Failed to load input file: " << args.inputFile << "\n";
        return 1;
    }
    
    std::vector<FacilityNode> nodes = std::move(layout.nodes);
    std::vector<LogicNet> nets = std::move(layout.nets);
    
    std::cout << "Loaded " << nodes.size() << " nodes and " << nets.size() << " nets\n";
    
    // Initialize grid and optimizer
    FixedOutlineGrid grid(args.gridWidth, args.gridHeight);
    CompactorSA sa;
    
    // Configure SA
    CompactorSA::SAConfig config;
    config.initialTemp = args.initialTemp;
    config.coolingRate = args.coolingRate;
    sa.config = config;
    sa.temperature = config.initialTemp;
    
    // Initialize optimizer
    sa.init(nodes, nets, grid);
    
    // Initial routing
    std::vector<RoutedNet> routedNets = Router::routeAll(nodes, nets, grid.width, grid.height, 
                                                          config.zeta, config.eta, config.enableDynamicPorts);
    sa.syncState(nodes, routedNets);
    
    std::cout << "\nStarting optimization...\n";
    std::cout << "Initial energy: " << sa.currentState.energy << "\n";
    std::cout << "  Overlap: " << sa.currentState.curOverlap << "\n";
    std::cout << "  Out of bounds: " << sa.currentState.curOOB << "\n";
    std::cout << "  Unrouted nets: " << sa.currentState.curUnrouted << "\n";
    std::cout << "\n";
    
    // Start optimization
    sa.start();
    
    int lastReport = 0;
    int reportInterval = args.iterations / 20; // Report 20 times during run
    if (reportInterval < 1000) reportInterval = 1000;
    
    // Run optimization loop
    while (sa.isRunning && sa.iterationCount < args.iterations) {
        sa.runBatch(1000);
        sa.getLatestNodes(nodes);
        
        // Update routing
        routedNets = Router::routeAll(nodes, nets, grid.width, grid.height, 
                                      config.zeta, config.eta, config.enableDynamicPorts);
        sa.syncState(nodes, routedNets);
        
        // Auto-shrink if enabled
        if (args.autoShrink) {
            float overlap = sa.calcOverlapArea();
            float oob = grid.calcOutOfBoundsPenalty(nodes);
            
            if (overlap == 0 && oob == 0 && sa.currentState.curUnrouted == 0 && sa.currentState.curPowerPenalty == 0) {
                if (grid.width > 5 && grid.height > 5) {
                    int iter = sa.iterationCount.load();
                    if ((iter / 200) % 2 == 0) grid.width--;
                    else grid.height--;
                    sa.refreshState();
                    
                    if (sa.currentState.curOverlap == 0 && sa.currentState.curOOB == 0 && 
                        sa.currentState.curUnrouted == 0 && sa.currentState.curPowerPenalty == 0) {
                        sa.bestState = sa.currentState;
                        sa.bestGridWidth = grid.width;
                        sa.bestGridHeight = grid.height;
                        sa.bestStateIsStale = false;
                    }
                }
            }
        }
        
        // Progress reporting
        if (sa.iterationCount - lastReport >= reportInterval) {
            lastReport = sa.iterationCount;
            float progress = (float)sa.iterationCount / args.iterations * 100.0f;
            std::cout << "Progress: " << (int)progress << "% "
                      << "| Iter: " << sa.iterationCount 
                      << " | Temp: " << sa.temperature
                      << " | Energy: " << sa.currentState.energy
                      << " | Grid: " << grid.width << "x" << grid.height
                      << "\n";
        }
    }
    
    sa.stop();
    
    std::cout << "\nOptimization complete!\n";
    std::cout << "Total iterations: " << sa.iterationCount << "\n";
    std::cout << "Final energy: " << sa.currentState.energy << "\n";
    std::cout << "Final grid: " << grid.width << "x" << grid.height << "\n";
    
    // Apply best state if available
    if (sa.hasBestState()) {
        nodes = sa.bestState.nodes;
        if (sa.bestGridWidth > 0 && sa.bestGridHeight > 0) {
            grid.width = sa.bestGridWidth;
            grid.height = sa.bestGridHeight;
        }
        std::cout << "Applied best valid state (energy: " << sa.bestState.energy << ")\n";
    }
    
    // LP compaction if enabled and valid
    if (args.enableLP) {
        float overlap = sa.calcOverlapArea();
        float oob = grid.calcOutOfBoundsPenalty(nodes);
        
        if (overlap == 0 && oob == 0) {
            std::cout << "\nApplying LP compaction...\n";
            CompactorLP::compact(nodes, nets);
            
            // Update grid dimensions
            int maxX = 0, maxY = 0;
            for (const auto& n : nodes) {
                maxX = std::max(maxX, n.x + n.getW());
                maxY = std::max(maxY, n.y + n.getH());
            }
            if (maxX > 0) grid.width = maxX;
            if (maxY > 0) grid.height = maxY;
            
            std::cout << "LP compaction complete. Final grid: " << grid.width << "x" << grid.height << "\n";
        } else {
            std::cout << "\nSkipping LP compaction (layout not valid)\n";
        }
    }

    // Final routing + exact state sync for output stats/metadata correction
    routedNets = Router::routeAll(nodes, nets, grid.width, grid.height,
                                  config.zeta, config.eta, config.enableDynamicPorts);
    sa.syncState(nodes, routedNets);

    // Ensure best-valid state metadata is up to date at save time.
    const bool currentValid =
        (sa.currentState.curOverlap == 0 && sa.currentState.curOOB == 0 &&
         sa.currentState.curUnrouted == 0 && sa.currentState.curPowerPenalty == 0);
    if (currentValid && (!sa.hasBestState() || sa.currentState.energy < sa.bestState.energy || sa.bestStateIsStale)) {
        sa.bestState = sa.currentState;
        sa.bestGridWidth = grid.width;
        sa.bestGridHeight = grid.height;
        sa.bestStateIsStale = false;
    }
    ensureBestValidState(sa, grid, nets, config.enableDynamicPorts);
    
    // Final statistics
    std::cout << "\nFinal Statistics:\n";
    std::cout << "  Overlap: " << sa.calcOverlapArea() << "\n";
    std::cout << "  Out of bounds: " << grid.calcOutOfBoundsPenalty(nodes) << "\n";
    int unrouted = 0;
    for (const auto& rn : routedNets) if (!rn.success) unrouted++;
    std::cout << "  Unrouted nets: " << unrouted << " / " << nets.size() << "\n";
    std::cout << "  Grid dimensions: " << grid.width << "x" << grid.height << "\n";
    
    // Save result
    std::cout << "\nSaving result to " << args.outputFile << "...\n";
    BlueprintParser::Layout outLayout;
    outLayout.nodes = nodes;
    outLayout.nets = nets;
    outLayout.optimizerState = makeOptimizerStateMetadata(sa);
    if (!BlueprintParser::saveLayout(outLayout, args.outputFile)) {
        std::cerr << "Error: Failed to save output file: " << args.outputFile << "\n";
        return 1;
    }
    
    std::cout << "Done!\n";
    return 0;
}

int main(int argc, char* argv[]) {
    // Parse command-line arguments
    CLIArgs cliArgs = parseCLIArgs(argc, argv);
    
    // Show help if requested
    if (cliArgs.showHelp) {
        printHelp();
        return 0;
    }

    if (cliArgs.noDebugOutput) {
        setDebugOutputEnabled(false);
    }
    
    // Initialize game data singleton
    GameData::instance();
    
    // Run in headless mode if requested
    if (cliArgs.headless) {
        return runHeadless(cliArgs);
    }

    // === GUI Mode (original code) ===
    
    // Window & Camera
    AppWindow appWindow;
    appWindow.init();
    
    // Grid setup (temporary sizing for camera centering)
    int initialGridW = 30, initialGridH = 30;
    appWindow.camera.target = { ((initialGridW / 2.0f) * AppWindow::CELL_SIZE) / 2.0f, (initialGridH * AppWindow::CELL_SIZE) / 2.0f };

    // Setup ImGui
    rlImGuiSetup(true); // true = dark theme
    ImGui::GetIO().IniFilename = nullptr; // Disable imgui.ini generation

    // State
    std::vector<FacilityNode> nodes;
    std::vector<LogicNet> nets;
    FixedOutlineGrid grid(initialGridW, initialGridH);
    CompactorSA sa;
    CompactorMT mt;
    ImGuiLayer gui;
    std::vector<RoutedNet> routedNets;
    bool routingDirty = true;

    // Start with empty layout
    sa.init(nodes, nets, grid);

    auto markRoutingDirty = [&]() {
        routingDirty = true;
        gui.isStale = true;
    };

    auto updateRoutes = [&](bool force = false) {
        if (!force && !routingDirty) return;
        routedNets = Router::routeAll(nodes, nets, grid.width, grid.height, gui.saConfig.zeta, gui.saConfig.eta, gui.saConfig.enableDynamicPorts);
        sa.syncState(nodes, routedNets);
        routingDirty = false;
    };

    auto refreshOptimizer = [&]() {
        sa.stop();
        mt.stop();
        sa.init(nodes, nets, grid);
        gui.isStale = true;
        routingDirty = true;
        updateRoutes(true);
    };

    auto applyLPAndShrink = [&]() {
        bool lpApplied = false;
        if (gui.enableLP) {
            float overlap = sa.calcOverlapArea();
            float oob = grid.calcOutOfBoundsPenalty(nodes);
            
            if (overlap == 0 && oob == 0) {
            CompactorLP::compact(nodes, nets);
            lpApplied = true;
            
            if (gui.autoShrink) {
                int maxX = 0, maxY = 0;
                for (const auto& n : nodes) {
                    maxX = std::max(maxX, n.x + n.getW());
                    maxY = std::max(maxY, n.y + n.getH());
                }
                if (maxX > 0) grid.width = maxX;
                if (maxY > 0) grid.height = maxY;
            }
            }
        }

        // ALWAYS recalculate routing to match the updated nodes!
        routingDirty = true;
        updateRoutes(true);

        if (lpApplied && sa.currentState.curOverlap == 0 && sa.currentState.curOOB == 0 &&
            sa.currentState.curUnrouted == 0 && sa.currentState.curPowerPenalty == 0) {
            sa.bestState = sa.currentState;
            sa.bestGridWidth = grid.width;
            sa.bestGridHeight = grid.height;
            sa.bestStateIsStale = false;
        }
    };

    // Main loop
    while (!appWindow.shouldClose()) {
        // --- Handle GUI actions ---
        if (gui.requestAddFacility) {
            sa.stop();
            Vector2 worldPos = GetScreenToWorld2D(gui.dropPos, appWindow.camera);
            int gx = (int)round(worldPos.x / AppWindow::CELL_SIZE);
            int gy = (int)round(worldPos.y / AppWindow::CELL_SIZE);
            
            FacilityNode newNode;
            int maxId = -1;
            for (const auto& n : nodes) if (n.id > maxId) maxId = n.id;
            newNode.id = maxId + 1;
            newNode.typeId = gui.dragFacilityId;
            newNode.x = gx;
            newNode.y = gy;
            const auto* ft = GameData::instance().getFacilityType(newNode.typeId);
            if (ft) {
                newNode.baseW = ft->gridW;
                newNode.baseH = ft->gridH;
            }
            nodes.push_back(newNode);
            
            sa.invalidateBestState();
            refreshOptimizer();
        }
        if (gui.requestStart) {
            grid.width = gui.gridWidth;
            grid.height = gui.gridHeight;
            sa.temperature = gui.saConfig.initialTemp;
            sa.config = gui.saConfig;
            sa.start();
        }
        if (gui.requestStop) {
            sa.stop();
            mt.stop();
            
            // Auto-restore grid to bestState if current state is invalid
            if (sa.hasBestState()) {
                bool currentInvalid = (sa.currentState.curOverlap > 0 || 
                                       sa.currentState.curOOB > 0 || 
                                       sa.currentState.curUnrouted > 0 ||
                                       sa.currentState.curPowerPenalty > 0);
                
                bool gridMismatch = (grid.width != sa.bestGridWidth || 
                                     grid.height != sa.bestGridHeight);
                
                if (currentInvalid && gridMismatch) {
                    // Restore grid to bestState dimensions
                    grid.width = sa.bestGridWidth;
                    grid.height = sa.bestGridHeight;
                    gui.gridWidth = grid.width;
                    gui.gridHeight = grid.height;
                    
                    // Restore nodes to bestState
                    nodes = sa.bestState.nodes;
                    sa.currentState = sa.bestState;
                    routingDirty = true;
                    updateRoutes(true);
                    sa.refreshState();
                }
            }
        }
        if (gui.requestReset) {
            sa.reset();
        }
        if (gui.requestApplyBest) {
            // Apply bestState if available
            if (sa.hasBestState()) {
                nodes = sa.bestState.nodes;
                sa.currentState = sa.bestState;
                
                // Restore grid dimensions from when bestState was saved
                if (sa.bestGridWidth > 0 && sa.bestGridHeight > 0) {
                    grid.width = sa.bestGridWidth;
                    grid.height = sa.bestGridHeight;
                    gui.gridWidth = grid.width;
                    gui.gridHeight = grid.height;
                }
                
                // Recalculate routing and refresh state
                routingDirty = true;
                updateRoutes(true);
                sa.refreshState();
                gui.isStale = false;
            }
        }
        if (gui.requestSave) {
            // Force exact route/stat sync before serializing metadata.
            routingDirty = true;
            updateRoutes(true);
            const bool currentValid =
                (sa.currentState.curOverlap == 0 && sa.currentState.curOOB == 0 &&
                 sa.currentState.curUnrouted == 0 && sa.currentState.curPowerPenalty == 0);
            if (currentValid && (!sa.hasBestState() || sa.currentState.energy < sa.bestState.energy || sa.bestStateIsStale)) {
                sa.bestState = sa.currentState;
                sa.bestGridWidth = grid.width;
                sa.bestGridHeight = grid.height;
                sa.bestStateIsStale = false;
            }
            ensureBestValidState(sa, grid, nets, gui.saConfig.enableDynamicPorts);

            BlueprintParser::Layout outLayout;
            outLayout.nodes = nodes;
            outLayout.nets = nets;
            outLayout.optimizerState = makeOptimizerStateMetadata(sa);
            BlueprintParser::saveLayout(outLayout, gui.filename);
        }
        if (gui.requestLoad) {
            BlueprintParser::Layout layout;
            if (BlueprintParser::loadLayout(layout, gui.filename)) {
                sa.stop();
                nodes = std::move(layout.nodes);
                nets = std::move(layout.nets);
                refreshOptimizer();
            }
        }

        if (gui.requestParallel && !mt.isRunning()) {
            sa.config = gui.saConfig;
            sa.temperature = gui.saConfig.initialTemp; 
            // Launch parallel SA in a background thread
            std::thread([&sa, &mt, &gui]() {
                mt.runParallel(sa, gui.threadCount, 500000); 
            }).detach();
        }

        // --- Run SA batch (non-blocking, per frame) ---
        static bool wasRunning = false;
        static double lastRouteUpdateTime = 0.0;
        if (sa.isRunning || mt.isRunning()) {
            wasRunning = true;
            if (sa.isRunning) {
                sa.runBatch(gui.stepsPerFrame);
                sa.getLatestNodes(nodes);
                markRoutingDirty();
            }
            
            // Thread-safe update from SA internal state
            if (mt.isRunning()) mt.getLatestNodes(sa, nodes);
            else sa.getLatestNodes(nodes);
            markRoutingDirty();

            gui.isStale = true;
            const double now = GetTime();
            const double routeUpdateIntervalSec = mt.isRunning() ? 0.20 : 0.08;
            if (now - lastRouteUpdateTime >= routeUpdateIntervalSec) {
                updateRoutes();
                lastRouteUpdateTime = now;
            }

            // Auto-Shrink logic (Main thread oversees this to avoid grid races)
            if (gui.autoShrink) {
                float overlap = sa.calcOverlapArea();
                float oob = grid.calcOutOfBoundsPenalty(nodes);

                if (overlap == 0 && oob == 0 && sa.currentState.curUnrouted == 0 && sa.currentState.curPowerPenalty == 0) {
                    // Try to shrink width or height (alternate fairly every 200 iterations)
                    if (grid.width > 5 && grid.height > 5) {
                        int iter = sa.iterationCount.load();
                        if ((iter / 200) % 2 == 0) grid.width--;
                        else grid.height--;
                        
                        gui.gridWidth = grid.width;
                        gui.gridHeight = grid.height;
                        sa.refreshState(); // Recalculate with new grid
                        markRoutingDirty();

                        // Since we shrunk, the current valid state (if overlap==0) is the new Best Valid for these dimensions
                        if (sa.currentState.curOverlap == 0 && sa.currentState.curOOB == 0 && sa.currentState.curUnrouted == 0 && sa.currentState.curPowerPenalty == 0) {
                            sa.bestState = sa.currentState;
                            sa.bestGridWidth = grid.width;
                            sa.bestGridHeight = grid.height;
                            sa.bestStateIsStale = false; // Fresh valid state
                        }
                    }
                }
            }
        }
        
        if (gui.boundsChanged) {
            grid.width = gui.gridWidth;
            grid.height = gui.gridHeight;
            // Only reheat if moving from a "working" (valid) state to potentially invalid
            if (sa.currentState.curOverlap == 0 && sa.currentState.curOOB == 0 && (sa.isRunning || mt.isRunning())) {
                sa.temperature = std::max(sa.temperature * 2.0f, sa.config.initialTemp);
            }
            sa.syncState(nodes, routedNets); // Ensure OOB and stats are updated for new grid size
            markRoutingDirty();
            gui.boundsChanged = false;
        } else if (!sa.isRunning) {
            lastRouteUpdateTime = 0.0;
            if (wasRunning) {
                wasRunning = false;
                // SA just finished. Run LP compaction if valid
                applyLPAndShrink();
            }
            updateRoutes();
            gui.gridWidth = grid.width;
            gui.gridHeight = grid.height;

            // Permanently update net ports if changed (auto-optimize port swaps)
            bool portChanged = false;
            for (const auto& rNet : routedNets) {
                if (rNet.success && rNet.netIdx >= 0 && rNet.netIdx < (int)nets.size()) {
                    if (nets[rNet.netIdx].srcPortIdx != rNet.srcPortIdx || nets[rNet.netIdx].dstPortIdx != rNet.dstPortIdx) {
                        nets[rNet.netIdx].srcPortIdx = rNet.srcPortIdx;
                        nets[rNet.netIdx].dstPortIdx = rNet.dstPortIdx;
                        portChanged = true;
                    }
                }
            }
            if (portChanged) markRoutingDirty();
        }

        if (gui.requestUndo) {
            sa.restoreSnapshot();
        }

        // --- Interactive mouse controls ---
        auto res = appWindow.handleInteraction(nodes, gui.panelRect);

        if (res.nodeDeleted) {
            int delId = res.targetNodeId;
            nets.erase(std::remove_if(nets.begin(), nets.end(),
                [delId](const LogicNet& net) { return net.srcId == delId || net.dstId == delId; }
            ), nets.end());
            nodes.erase(nodes.begin() + res.targetNodeIdx);
            
            sa.invalidateBestState();
            refreshOptimizer();
        } else if (res.nodeMoved) {
            sa.invalidateBestState();
            sa.syncState(nodes); // Keep basic stats up to date while dragging
            gui.isStale = true;
            markRoutingDirty();
        }

        // Process drag-and-drop connections
        if (processConnectionRequest(nodes, nets, appWindow.reqConnect)) {
            sa.invalidateBestState();
            refreshOptimizer();
        }

        // Process deletion of connections via right-click
        if (processDeleteRequest(nodes, nets, appWindow.reqDelete)) {
            sa.invalidateBestState();
            refreshOptimizer();
        }

        // Process rotation of facility via right-click
        if (processRotateRequest(nodes, appWindow.reqRotate)) {
            sa.invalidateBestState();
            refreshOptimizer();
        }

        // --- Render ---
        appWindow.beginFrame();

        BeginMode2D(appWindow.camera);
        {
            appWindow.drawGrid(grid);
            appWindow.drawConnections(nodes, nets, routedNets);
            appWindow.drawRoutes(routedNets);
            appWindow.drawFacilities(nodes);
            
            if (!gui.dragFacilityId.empty()) {
                appWindow.drawDragPreview(gui.dragFacilityId);
            }
        }
        EndMode2D();

        // ImGui overlay
        rlImGuiBegin();
        gui.render(sa, mt, grid, nodes, nets, routedNets);
        rlImGuiEnd();

        appWindow.endFrame();
    }

    // Cleanup
    rlImGuiShutdown();
    appWindow.shutdown();

    return 0;
}
