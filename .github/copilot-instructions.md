# Copilot Instructions

Build, test, lint, and benchmark scripts are centralized in `package.json` (see `README.md` for usage).

## Repository Layout

```text
engine/
├── CMakeLists.txt           # endfield_core, endfield_wasm, native CLI (+ optional legacy native GUI)
└── src/
    ├── core/                # FacilityNode, LogicNet, IOLineConfig, GameData, BlueprintParser, Debug
    ├── optimizer/           # CompactorSA*, CompactorMT, CompactorLP*, ConstraintGeometry, WolongGeometry,
    │                        # PylonManager, Router*, IncrementalRouter, StateHelpers, OptimizerSessionEdits, FixedOutlineGrid
    ├── cli/                 # main.cpp, Arguments, HeadlessRunner
    ├── wasm/                # Emscripten embind bridge (WasmBindings.cpp)
    └── native-gui/          # Optional legacy Raylib + Dear ImGui UI
web/                         # React + TypeScript + HTML5 Canvas Web GUI (Vite + Web Worker)
├── public/images/facilities/# 50 in-game facility PNG icons keyed by uppercase ID
├── generated/wasm/          # (gitignored) Compiled Emscripten JS/WASM outputs
└── src/                     # app/, domain/ (types, diagnostics, geometry, stateTransforms, i18n, layoutShare, starterPresets), engine/, features/{canvas,sidebar}/, styles/
data/                        # Immutable game tables (facilities, items, recipes JSON) + lang/*.json (en, ko, ja, zh-Hans, zh-Hant)
tests/                       # engine/ (CTest), wasm/ (verify-wasm.mjs), web/ (Vitest), benchmarks/
scripts/                     # sync_game_data.py (--check, --sync-lang, --sync-images)
docs/                        # Doxyfile, generate_docs.sh
```

## Core Architecture & Invariants

- **Pipeline**: `BlueprintParser` → `CompactorSA` / `CompactorMT` → `CompactorLP` → `Router` → `BlueprintParser`.
- **Energy arithmetic**: Integer-only (`int64_t` accumulation scaled by `PENALTY_SCALE = 1000`). Keep incremental delta updates consistent with full `refreshState()`.
- **Routing & Ports**: Use `getWorldPorts()`, `getW()`, and `getH()` for rotation-aware geometry. During SA, `perturbLocal` uses `RouteCache` replay / `IncrementalRouter`; finalization and interactive edits run exact uncached `Router::routeAll()`. Belt and pipe occupancy layers are independent.
- **Validity tracking**: Track `bestValidState` (zero overlap, OOB, unrouted, power, IO/region/bus/water/conduit penalties) separately from `bestState`.
- **Thread safety (`CompactorMT`)**: Protect shared state with `stateMutex_` (`std::shared_mutex`), coordinate threads with atomics, and keep RNG and caches per-worker.
- **Immutability & serialization**: `GameData::instance()` definitions (`FacilityType`, `ItemDef`, `Recipe`, `LocaleTable`) are read-only after startup. Keep JSON serialization in `BlueprintParser.cpp` backward-compatible with existing `layout.json` files.
- **WASM / Asset placement**: `engine/CMakeLists.txt` embeds all of `data/` into `endfield_wasm.wasm`; keep static visual assets in `web/public/` so WASM stays compact.

## Coding Conventions

- **C++17**: `#pragma once`, `const`-correctness, `.clang-format`, zero `-Wall -Wextra` (`/W4`) warnings. Wrap debug-only code in `#ifdef DEBUG_OUTPUT` using `DEBUG_LOG(module, msg)`.
- **Tests**: Keep all tests under root `tests/` (`tests/engine/`, `tests/wasm/`, `tests/web/`, `tests/benchmarks/`), never inside `web/src/` or `engine/src/`.
- **Data & i18n**: Structural JSON in `data/` uses uppercase IDs without inline display names; localized names live in `data/lang/*.json`. Validate with `python3 scripts/sync_game_data.py --check`.
- **Scope**: Keep diffs minimal and update `README.md` / `CHANGELOG.md` / this file only when behavior or structure changes.
