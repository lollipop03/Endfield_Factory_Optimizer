# Project File Summaries

This document summarizes the current repository files and key directories.

---

## Root Directory

### Build and project configuration
- **`CMakeLists.txt`**: Main CMake build configuration (C++17, dependencies, executable target, debug-output flag).
- **`Doxyfile`**: Doxygen configuration for API documentation generation.
- **`.gitignore`**: Ignore patterns for local build outputs, caches, generated files, and editor artifacts.
- **`compile_commands.json`**: Compilation database used by IDE/LSP tooling.

### Core documentation and policy files
- **`README.md`**: Project overview, key features, quick start, validation, release packaging, and license pointer.
- **`CONTRIBUTING.md`**: Contribution workflow, issue guide, coding and commit guidance, and pull request checklist.
- **`CODE_OF_CONDUCT.md`**: Community behavior expectations and reporting guidance.
- **`LICENSE`**: MIT license text.

### Scripts and runtime assets
- **`generate_docs.sh`**: Generates API documentation into `docs/doxygen/`.
- **`test_logistics_module.sh`**: End-to-end logistics validation script for SA/MT-SA, routing, and persistence checks.
- **`layout.json`**: Default/sample input layout.
- **`layout_test.json`, `layout_test2.json`, `layout_test3.json`, `layout_test4.json`**: Additional test layouts.
- **`logistics_crossing_test.json`, `logistics_io_attach_test.json`, `logistics_same_side_overlap_test.json`**: Focused logistics/routing regression layouts.

---

## Source Code (`src/`)

### Application entry
- **`main.cpp`**: Main loop and mode orchestration (GUI/headless lifecycle).

### Core (`src/Core/`)
- **`FacilityNode.h`**: Facility instance model (position, size, rotation, recipe, port projection).
- **`LogicNet.h`**: Net/connection model between facilities and ports.
- **`IOLineConfig.h`**: IO line metadata and directional configuration.
- **`BlueprintParser.h/cpp`**: JSON import/export for layouts and optimizer state.
- **`GameData.h/cpp`**: Loads and indexes facilities, items, and recipes.
- **`Debug.h/cpp`**: Compile-time-guarded debug logging utilities.

### CLI (`src/CLI/`)
- **`Arguments.h/cpp`**: Command-line parsing, defaults, validation, and help output.
- **`HeadlessRunner.h/cpp`**: Headless execution flow and output writing.

### GUI (`src/GUI/`)
- **`AppWindow.h/cpp`**: Rendering, camera, and grid interaction.
- **`ImGuiLayer.h/cpp`**: Controls/panels and user action flags.
- **`GuiRunner.h/cpp`**: GUI startup and frame loop coordination.
- **`EventHandlers.h/cpp`**: Interactive edit/connect/delete event handling.

### WebAssembly (`src/WASM/`)
- **`WasmBindings.cpp`**: Emscripten `embind` wrapper exposing `GameData` and `OptimizerSession` (full snapshots + compact live frames) to JavaScript/TypeScript.

### Web GUI (`web/`)
- **`web/src/worker/optimizer.worker.ts`**: Dedicated Web Worker running Emscripten WASM off the main thread with throttled live-frame updates.
- **`web/src/api/optimizerClient.ts`**: Extensible `OptimizerBackend` client wrapping the Worker RPC protocol.
- **`web/src/canvas/`**: Pure 2D HTML5 Canvas renderer, color map, and hit-test geometry.
- **`web/src/components/`**: Interactive `FactoryCanvas` and tabbed `Sidebar` (`FacilitiesTab`, `IOLinesTab`, `ControlsTab`).
- **`web/scripts/verify-wasm.mjs` & `web/scripts/run-benchmarks.mjs`**: Automated WASM smoke tests and timed optimization benchmark runner.

### Benchmarks (`benchmarks/`)
- **`benchmarks/cases.json`**: Timed optimization benchmark cases verifying layout validity and final bounding box size.

### Optimizer (`src/Optimizer/`)
- **`CompactorSA.h/cpp`**: Single-threaded simulated annealing engine.
- **`CompactorMT.h/cpp`**: Multi-threaded simulated annealing engine.
- **`CompactorLP.h/cpp`**: LP-based post-compaction stage.
- **`Router.h/cpp`**: Grid routing/pathfinding for logic nets.
- **`StateHelpers.h/cpp`**: State calculation and conversion helpers.
- **`FixedOutlineGrid.h`**: Grid boundary/placement constraints.

---

## Data Files (`data/`)

- **`facilities.json`**: Facility definitions (id, display metadata, dimensions, power/tier).
- **`items.json`**: Item definitions and attributes.
- **`recipes.json`**: Production recipe definitions and facility compatibility.

---

## Documentation (`docs/`)

- **`docs/file_summaries.md`**: This summary file.
- **`docs/doxygen_guide.md`**: Doxygen setup and generation guide.
- **`docs/doxygen/`**: Generated API documentation output.

---

## GitHub Configuration (`.github/`)

- **`.github/copilot-instructions.md`**: Repository-specific Copilot coding instructions.
- **`.github/workflows/cmake-multi-platform.yml`**: Multi-platform CMake CI/CD workflow that builds Linux/Windows/macOS artifacts and publishes tag releases.
- **`.github/workflows/web-wasm.yml`**: CI workflow building headless native CLI, Emscripten WASM module, timed optimization benchmarks, and production Web GUI bundle.
- **`.github/ISSUE_TEMPLATE/bug_report.md`**: Bug report template.
- **`.github/ISSUE_TEMPLATE/feature_request.md`**: Feature request template.

---

## Third-Party Libraries (`vendor/`)

- **`vendor/raylib_lib/`**: Prebuilt Raylib headers and static library used by the GUI build.

---

## Local/Generated Directories

- **`build/`**: CMake build tree and compiled binaries.
- **`.cache/`**: Tooling caches (for example clangd index data).
- **`.agents/`**: Local agent workspace artifacts.
- **`.git/`**: Git metadata and history.
