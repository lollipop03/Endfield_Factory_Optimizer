# Project File Summaries

This document provides a comprehensive overview of all files in the **Endfield Factory Optimizer** project.

---

## Root Directory

### Main Application
- **`src/main.cpp`**: Application entry point. Parses CLI arguments, initializes game data, launches GUI or headless mode, orchestrates optimizer lifecycle and state management.

### Build & Configuration
- **`CMakeLists.txt`**: CMake build configuration. Manages dependencies (Raylib, ImGui, nlohmann-json), compilation flags, and debug output toggle (`ENABLE_DEBUG_OUTPUT`).
- **`compile_commands.json`**: Clang compilation database for IDE/LSP integration (auto-generated).
- **`.gitignore`**: Git exclusion patterns for build artifacts, caches, and temporary files.

### Data Files
- **`layout.json`**: Default/sample factory layout for testing and loading.
- **`layout_test*.json`**: Additional test layouts for validation and performance testing.

### Documentation
- **`README.md`**: Project overview and basic usage instructions.
- **`LICENSE`**: MIT License text.

---

## Source Code: Core (`src/Core/`)
Fundamental data structures, parsing, and game data management.

### Data Structures
- **`FacilityNode.h`**: Represents a physical factory building instance with position (x, y), dimensions, rotation (0/90/180/270°), recipe assignment, and port connections. Includes rotation-aware dimension and port position calculation.
  
- **`LogicNet.h`**: Represents a logical connection (net) between facility ports. Stores producer/consumer nodes, port indices, and routing metadata (path, wire length, bend count).

- **`IOLineConfig.h`**: Configuration for AIC IO Lines (stretchable edges for IO Loaders/Unloaders). Defines 9-direction compass grid with north/west active for current region.

### Parsing & Serialization
- **`BlueprintParser.h/cpp`**: JSON serialization/deserialization for factory layouts. Loads/saves facility nodes, logic nets, grid boundaries, IO line configs. Supports legacy format migration and statistics export.

### Game Data Management
- **`GameData.h/cpp`**: Singleton manager for immutable game definitions. Loads `facilities.json`, `items.json`, `recipes.json` at startup. Provides lookup by ID for facility types, recipes, item metadata.

### Debug Infrastructure
- **`Debug.h/cpp`**: Compile-time optional debug logging system. Outputs to stderr when `DEBUG_OUTPUT` is defined via CMake. Runtime toggle via `Debug::setOutputEnabled()` or `--debug-output` flag.

---

## Source Code: CLI (`src/CLI/`)
Command-line interface and headless optimization mode.

- **`Arguments.h/cpp`**: Parses command-line arguments (input/output files, threads, iterations, debug flags). Validates options and provides `printHelp()` function.

- **`HeadlessRunner.h/cpp`**: Headless optimization runner. Loads layout from JSON, configures and runs SA/MT-SA optimizer, optionally applies LP compaction and routing, saves results to JSON output.

---

## Source Code: GUI (`src/GUI/`)
Graphical user interface using Raylib and Dear ImGui.

### Window & Rendering
- **`AppWindow.h/cpp`**: Raylib window manager. Handles camera controls (pan, zoom), mouse interactions (click, drag), grid rendering, facility rendering with colors/labels, connection line rendering.

- **`GuiRunner.h/cpp`**: GUI mode entry point. Initializes window and ImGui, manages main rendering loop, coordinates optimizer execution with UI updates.

### User Interface
- **`ImGuiLayer.h/cpp`**: ImGui control panel implementation. Provides facility palette, optimization controls (start/stop/reset), parameter tuning sliders, statistics display, import/export buttons.

### Event Processing
- **`EventHandlers.h/cpp`**: Processes user interaction events (connect/disconnect/rotate/delete facilities). Validates actions and modifies layout state accordingly.

---

## Source Code: Optimizer (`src/Optimizer/`)
Core optimization algorithms and routing.

### Simulated Annealing (Single-Threaded)
- **`CompactorSA.h/cpp`**: Single-threaded Simulated Annealing optimizer. Minimizes multi-objective energy function (wire length, overlaps, out-of-bounds, unrouted nets, bends, power distance, IO line attachment). Uses integer arithmetic with incremental delta calculations for performance. Supports perturbations: Move, Swap, Rotate, SmallMove.

### Simulated Annealing (Multi-Threaded)
- **`CompactorMT.h/cpp`**: Multi-threaded SA optimizer based on Vales et al. (2003). Runs independent SA threads with periodic state exchange to maintain diversity. Thread-safe state management with shared mutexes. Aggregates best valid state across all threads.

### Linear Programming Compaction
- **`CompactorLP.h/cpp`**: Post-SA refinement using Linear Programming. Compacts valid layouts by moving facilities closer while preserving topology and avoiding overlaps. Minimizes grid footprint without changing routing.

### Routing
- **`Router.h/cpp`**: A* grid-based pathfinding for facility connections. Finds paths between ports that minimize wire length and bend count while avoiding obstacles. Supports multi-net routing with cached results.

### State Management
- **`StateHelpers.h/cpp`**: Utility functions for optimizer state validation and conversion. Calculates overlaps, out-of-bounds counts, unrouted net penalties. Converts SA states to exportable statistics.

### Grid System
- **`FixedOutlineGrid.h`**: Grid boundary constraint system. Enforces fixed outline dimensions and validates facility placement within bounds.

---

## Data Files (`data/`)
Game-specific metadata in JSON format.

- **`facilities.json`**: Facility type definitions (dimensions, port locations, categories, power requirements).
- **`items.json`**: Item/material definitions (names, categories, tier levels).
- **`recipes.json`**: Production recipe mappings (input/output items, facility compatibility, production rates).
- **`*.json.debug`**: Debug versions with additional metadata for development.

---

## Documentation (`docs/`)
Design documents and technical guides for developers and AI agents.

- **`agents.md`**: Comprehensive technical guide for AI agents. Describes architecture, data flow, optimization pipeline, coding conventions, and common tasks.
- **`file_summaries.md`**: This file. Quick reference for all project files.
- **`implementation_plan.md`**: Feature implementation roadmaps and technical specifications.
- **`task.md`**: Task tracking and checklists for ongoing development.
- **`walkthrough.md`**: Development session summaries and verification logs.
- **`refactor_instructions.md`**: Guidelines for specific refactoring tasks.

---

## Agent Documentation (`.agents/`)
Session logs, test scripts, and agent-specific instructions.

### Core Agent Docs
- **`README.md`**: Agent workflow documentation and usage guidelines.
- **`copilot-instructions.md`**: Detailed instructions for GitHub Copilot agent behavior.
- **`rules/code-guide.md`**: Comprehensive coding conventions and technical rules.

### Test Scripts
- **`test-mt-st-sa.sh`**: Shell script comparing single-threaded vs multi-threaded SA performance.
- **`test_routing_persistence.sh`**: Validates routing state persistence across layout saves/loads.

### Feature Documentation
- **`ROUTING_PERSISTENCE_FEATURE.md`**: Design doc for routing state serialization.
- **`cli-debug-feature.md`**: Debug output system implementation notes.
- **`optimization-features.md`**: Optimization algorithm enhancements and tuning.
- **`mt-simulated-annealing/`**: Multi-threading SA research papers and reference implementations.

### Session Logs
- **`session-summary.md`**: Agent interaction summaries.
- **`MT_SA_FIX_SUMMARY.md`**: Multi-threading bug fix documentation.
- **`test-execution-report.md`**: Test run results and performance metrics.
- **`pr_review.md`**: Pull request review notes.
- **`merge-verification.md`**: Merge conflict resolution logs.
- **`plan.md`**: Current task planning and progress tracking.

### Test Outputs (`.agents/test_output/`)
- Various `*.json` files: Test layout outputs from SA/MT-SA runs.
- `*.log` files: Execution logs and debug traces.

---

## GitHub Configuration (`.github/`)

- **`copilot-instructions.md`**: Repository-level Copilot configuration.
- **`ISSUE_TEMPLATE/bug_report.md`**: GitHub issue template for bug reports.
- **`ISSUE_TEMPLATE/feature_request.md`**: GitHub issue template for feature requests.

---

## External Dependencies (`vendor/`)

- **`raylib_lib/`**: Pre-compiled Raylib static library (graphics and windowing).
  - `include/`: Raylib header files.
  - `lib/`: Static library binaries.

---

## Build Artifacts (`build/`)
Generated during compilation (ignored by git).

- **`Endfield_Factory_Optimizer`**: Compiled executable binary.
- CMake cache, object files, and intermediate build products.

---

## Cache (`.cache/`)
IDE and language server caches (ignored by git).

- **`clangd/index/`**: Clangd LSP index files for code navigation and IntelliSense.

---

## Version Control (`.git/`)
Git repository metadata and history (standard git structure).
