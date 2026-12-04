# Project File Summaries

This document summarizes the current repository files and key directories.

---

## Root Directory

### Build and project configuration
- **`CMakeLists.txt`**: Root CMake configuration (C++17, global options including `ENABLE_SANITIZER`, shared `nlohmann_json`, delegates to `engine/`).
- **`CMakePresets.json`**: Standard CMake presets (`headless`, `native-gui`, `debug`, `headless-asan`, `headless-tsan`) outputting under `build/<preset>`.
- **`package.json`**: Root task runner scripts (`build:cli`, `build:wasm`, `web:dev`, `web:lint`, `web:test`, `web:typecheck`, `web:build`, `test:engine`, `test:lp`, `test:asan`, `test:tsan`, `test:wasm`, `benchmark`, `benchmark:router`, `benchmark:full`, `benchmark:scale`, `docs:generate`).
- **`.clang-format`**: C++17 formatting configuration for `engine/` and `tests/`.
- **`.gitignore`**: Ignore patterns for local build outputs, generated WASM artifacts, caches, and editor files.

### Core documentation and policy files
- **`README.md`**: Project overview, key features, quick start, validation, release packaging, and license pointer.
- **`CHANGELOG.md`**: Keep a Changelog release history and SemVer versioning policy.
- **`CONTRIBUTING.md`**: Contribution workflow, issue guide, coding and commit guidance, and pull request checklist.
- **`CODE_OF_CONDUCT.md`**: Community behavior expectations and reporting guidance.
- **`LICENSE`**: MIT license text.

---

## C++ Engine (`engine/`)

- **`engine/CMakeLists.txt`**: Defines `endfield_core`, `endfield_wasm` (Emscripten -> `web/generated/wasm/`), and native `Endfield_Factory_Optimizer` (CLI + optional legacy Raylib/ImGui GUI).

### Core (`engine/src/core/`)
- **`FacilityNode.h`**: Facility instance model (position, size, rotation, recipe, port projection).
- **`LogicNet.h`**: Net/connection model between facilities and ports.
- **`IOLineConfig.h`**: IO line metadata and directional configuration.
- **`BlueprintParser.h/cpp`**: JSON import/export for layouts and optimizer state.
- **`GameData.h/cpp`**: Loads and indexes facilities, items, recipes, and `data/lang/*.json` localized display names.
- **`Debug.h/cpp`**: Compile-time-guarded debug logging utilities.

### Optimizer (`engine/src/optimizer/`)
- **`CompactorSA.h/cpp`**, **`CompactorSAInternal.h`**, **`CompactorSAMetrics.cpp`**, **`CompactorSAPerturb.cpp`**: Single-threaded simulated annealing engine split across lifecycle/LP-bridge, energy/route metrics, and perturbation moves.
- **`CompactorMT.h/cpp`**: Multi-threaded simulated annealing engine.
- **`CompactorLP.h/cpp`**, **`CompactorLPInternal.h`**, **`CompactorLP1D.cpp`**: Mixed difference-constraint LP compactor split across the 1D difference-constraint solver and multi-stage orchestrator / empty-line folding.
- **`ConstraintGeometry.h/cpp`**, **`WolongGeometry.cpp`**: Shared Pylon electrical coverage, Valley IV IO, conduit, and Wolong Depot Bus / exterior water docking geometry helpers.
- **`Router.h/cpp`**, **`RouterInternal.h`**, **`RouterVerify.cpp`**, **`IncrementalRouter.cpp`**: Dual-layer orthogonal A* router split across full routing, physical route verification, and 3-stage incremental SA routing.
- **`StateHelpers.h/cpp`**, **`OptimizerSessionEdits.cpp`**: Shared `OptimizerSession` lifecycle/finalization and interactive layout editing helpers.
- **`FixedOutlineGrid.h`**: Grid boundary/placement constraints.

### CLI (`engine/src/cli/`)
- **`main.cpp`**: Application entry point and mode orchestration (headless/native GUI lifecycle).
- **`Arguments.h/cpp`**: Command-line parsing, defaults, validation, and help output.
- **`HeadlessRunner.h/cpp`**: Headless execution flow and output writing.

### WebAssembly Bridge (`engine/src/wasm/`)
- **`WasmBindings.cpp`**: Emscripten `embind` wrapper exposing `GameData` and `OptimizerSession` (full snapshots + compact live frames) to JavaScript/TypeScript.

### Optional Native GUI (`engine/src/native-gui/`)
- **`AppWindow.h/cpp`**: Raylib rendering, camera, and grid interaction.
- **`ImGuiLayer.h/cpp`**: Dear ImGui controls/panels and user action flags.
- **`GuiRunner.h/cpp`**: Native GUI startup, frame loop, and `OptimizerSession` delegation.

---

## Web GUI (`web/`)

- **`web/package.json`**, **`web/vite.config.ts`**, **`web/tsconfig.json`**, **`web/eslint.config.js`**, **`web/index.html`**: React + TypeScript + Vite + ESLint + Vitest configuration with `@/` (`src/`) and `@wasm/` (`generated/wasm/`) path aliases.
- **`web/public/images/facilities/`**: Static facility PNG icons (50 official isometric PNGs) keyed by uppercase facility ID.
- **`web/generated/wasm/`** *(gitignored)*: Emscripten-compiled `endfield_wasm.js` and `endfield_wasm.wasm` outputs (kept outside `web/src/`).
- **`web/src/main.tsx`**: React entry point.
- **`web/src/app/App.tsx`**: Top-level application shell and optimizer session coordination.
- **`web/src/domain/`**: Pure TypeScript domain types (`types.ts`), port/node geometry helpers (`geometry.ts`), live-frame state transforms (`stateTransforms.ts`), and multi-language localization helpers (`i18n.ts`).
- **`web/src/engine/`**: Unified WASM & Worker RPC boundary (`backend.ts`, `protocol.ts`, `workerClient.ts`, `optimizer.worker.ts`, `wasm.types.ts`, `wasm-env.d.ts`, `index.ts`).
- **`web/src/features/canvas/`**: Interactive 2D HTML5 Canvas viewport (`FactoryCanvas.tsx`, `renderer.ts`, `viewportGeometry.ts`, `colors.ts`, `facilityImages.ts`).
- **`web/src/features/sidebar/`**: Tabbed sidebar panels (`Sidebar.tsx`, `FacilitiesTab.tsx`, `IOLinesTab.tsx`, `ControlsTab.tsx`).
- **`web/src/styles/index.css`**: Application stylesheet.

---

## Tests & Benchmarks (`tests/`)

- **`tests/engine/TestAssert.h`**: Shared C++ test assertion macros (`CHECK`, `CHECK_EQ`, `CHECK_LE`, `CHECK_GE`, etc.) with value diagnostics.
- **`tests/engine/CompactorLPTests.cpp`**: Deterministic C++ unit tests for `CompactorLP` (CTest target `endfield_compactor_lp_tests`).
- **`tests/engine/RouterTests.cpp`**: Correctness, invariant, and differential C++ unit tests for `Router`, `RouteCache`, `FacilityNode`, `CompactorSA`, and `CompactorMT` (CTest target `endfield_router_tests`).
- **`tests/wasm/verify-wasm.mjs`**: Automated WASM smoke test checking embedded game data, edits, ST-SA run, routing, and JSON round-trip.
- **`tests/web/`**: Vitest pure TypeScript unit tests (`facilityImages.test.ts`, `geometry.test.ts`, `i18n.test.ts`, `stateTransforms.test.ts`, `viewportGeometry.test.ts`) for Web domain, localization, artwork manifest, and viewport geometry helpers (`npm run web:test`).
- **`tests/benchmarks/RouterBenchmark.cpp`**: Native C++ microbenchmark comparing incremental vs. full routing (target `endfield_router_bench`).
- **`tests/benchmarks/cases.json`**: Timed optimization benchmark cases verifying layout validity and final bounding box size.
- **`tests/benchmarks/run-benchmarks.mjs`**: Timed WASM benchmark runner with optional native CLI round-trip verification.
- **`tests/benchmarks/scale-cases.json`**: Large-scale (32–50 facility) Valley IV and Wolong benchmark cases comparing ST-SA vs. MT-SA.
- **`tests/benchmarks/run-scale-benchmarks.mjs`**: Native CLI large-scale and MT-SA benchmark runner.

---

## Data Files (`data/`) & Scripts (`scripts/`)

- **`facilities.json`**: Facility structural definitions (uppercase ID, dimensions, ports, power/tier).
- **`items.json`**: Item structural definitions and transport attributes (uppercase ID, tier, liquid/gas flags).
- **`recipes.json`**: Production recipe definitions and facility compatibility.
- **`lang/`**: Localized display-name lookup tables keyed by uppercase facility/item ID (`en.json`, `ko.json`, `ja.json`, `zh-Hans.json`, `zh-Hant.json`).
- **`scripts/sync_game_data.py`**: Syncs and validates `data/*.json`, `data/lang/*.json`, and `web/public/images/facilities/` against upstream community repositories (`--sync-lang`, `--sync-images`, `--check` for offline validation).

---

## Documentation (`docs/`)

- **`docs/generate_docs.sh`**: Generates API documentation using `docs/Doxyfile` into `docs/doxygen/` (also runnable via `npm run docs:generate`).
- **`docs/Doxyfile`**: Doxygen configuration scanning `engine/src/`.
- **`docs/file_summaries.md`**: This summary file.
- **`docs/doxygen_guide.md`**: Doxygen setup and generation guide.
- **`docs/doxygen/`** *(gitignored)*: Generated API documentation output.

---

## GitHub Configuration (`.github/`)

- **`.github/copilot-instructions.md`**: Repository-specific coding instructions.
- **`.github/workflows/cmake-multi-platform.yml`**: Multi-platform CMake CI/CD workflow building Linux/Windows/macOS release artifacts.
- **`.github/workflows/web-wasm.yml`**: CI workflow building headless CLI, Emscripten WASM module, C++ ASan/UBSan & TSan sanitizer suites, WASM smoke tests, timed benchmarks, native large-scale ST vs. MT-SA benchmarks, and production Web GUI bundle.
- **`.github/ISSUE_TEMPLATE/`**: Bug report and feature request templates.

---

## Third-Party & Local Directories

- **`vendor/raylib_lib/`**: Optional prebuilt Raylib headers and static library for native GUI builds.
- **`build/`**: CMake build trees (`build/headless`, `build/native-gui`, `build/debug`, `build/wasm`).
- **`.cache/`**, **`.agents/`**, **`.git/`**: Local tooling caches and git metadata.
