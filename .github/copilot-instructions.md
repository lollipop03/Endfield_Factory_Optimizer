# Endfield Factory Optimizer: Copilot Instructions

## Build, Test, and Lint Commands

### Build
```bash
# Release build (optimized)
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j

# Debug build
cmake -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j

# Enable debug logging (outputs to stderr)
cmake -B build -DCMAKE_BUILD_TYPE=Debug -DENABLE_DEBUG_OUTPUT=ON
cmake --build build -j

# Headless-only build (no Raylib/ImGui/OpenGL dependencies)
cmake -B build-headless -DCMAKE_BUILD_TYPE=Release -DBUILD_NATIVE_GUI=OFF
cmake --build build-headless -j

# Emscripten WebAssembly build (outputs to web/src/wasm/generated/)
emcmake cmake -B build-wasm -DCMAKE_BUILD_TYPE=Release
cmake --build build-wasm -j

# Web GUI (TypeScript + Vite + React) & timed benchmarks
cd web && npm install && npm run test:wasm && npm run benchmark && npm run typecheck && npm run build
```

### Run
```bash
# GUI mode (default)
./build/Endfield_Factory_Optimizer

# Headless optimization
./build/Endfield_Factory_Optimizer --headless --input layout.json --output result.json

# With debug output enabled (requires ENABLE_DEBUG_OUTPUT compile flag)
./build/Endfield_Factory_Optimizer --debug-output

# Run MT-SA with 4 threads
./build/Endfield_Factory_Optimizer --headless --threads 4 --iterations 50000
```

### Testing
No formal test framework currently exists. Manual testing is done via:
```bash
# Logistics validation script (ST-SA, MT-SA, crossing, IO attachment, persistence)
./test_logistics_module.sh
```

## High-Level Architecture

### Project Structure
```
src/
├── Core/           # Data structures and parsing
│   ├── FacilityNode.h        # Factory building representation
│   ├── LogicNet.h            # Connection/net representation
│   ├── GameData.*            # Singleton for game-specific data
│   ├── BlueprintParser.*     # JSON layout loading/saving
│   └── Debug.*               # Debug logging infrastructure
├── Optimizer/      # Optimization algorithms
│   ├── CompactorSA.*         # Single-threaded Simulated Annealing
│   ├── CompactorMT.*         # Multi-threaded Simulated Annealing
│   ├── CompactorLP.*         # Linear Programming compaction
│   ├── Router.*              # A* routing for connections
│   ├── StateHelpers.*        # State calculation utilities
│   └── FixedOutlineGrid.h    # Grid boundary constraints
├── GUI/            # Graphical interface (Raylib + ImGui)
│   ├── AppWindow.*           # Window, camera, rendering
│   ├── ImGuiLayer.*          # UI controls and panels
│   ├── GuiRunner.*           # GUI mode entry point
│   └── EventHandlers.h       # Input event handling
├── CLI/            # Command-line interface
│   ├── Arguments.*           # CLI argument parsing
│   └── HeadlessRunner.*      # Headless mode entry point
├── WASM/           # Emscripten embind bridge (WasmBindings.cpp)
└── main.cpp        # Application entry point and main loop

web/                # TypeScript + React + HTML5 Canvas Web GUI (Vite + Web Worker)
benchmarks/         # Timed optimization benchmark cases (cases.json)
```

### Optimization Pipeline
1. **Simulated Annealing (SA)**: Primary optimization algorithm that minimizes a multi-objective energy function including:
   - Wire length (Manhattan distance or routed path length)
   - Facility overlaps
   - Out-of-bounds placement
   - Unrouted nets
   - Wire bend count
   - Power supply distance
   - IO line attachment

2. **Multi-Threading Strategy**: CompactorMT implements parallel SA using the approach from Vales et al. (2003) - multiple independent SA threads with periodic state exchanges to maintain diversity.

3. **Linear Programming (LP) Compaction**: Post-SA refinement that compacts valid layouts while preserving topology.

4. **A* Routing**: Grid-based router that finds paths for logical connections between facility ports, avoiding obstacles and minimizing bends.

### Key Data Flow
```
JSON Layout → BlueprintParser → FacilityNode + LogicNet
                                        ↓
                           CompactorSA/CompactorMT (optimization)
                                        ↓
                              CompactorLP (refinement)
                                        ↓
                                  Router (path finding)
                                        ↓
                    BlueprintParser → Optimized JSON Layout
```

### Energy Function
All penalties use **integer arithmetic** for performance (scaled by `PENALTY_SCALE = 1000`). The energy function is:

```
E = α·wireLen + β·overlap + γ·OOB + ε·unrouted + ζ·bends + θ·power + ι·ioLine
```

Default weights are defined in `CompactorSA::SAConfig`. Incremental delta calculations avoid full state recalculation on each perturbation.

## Key Conventions

### Code Style
- Use `#pragma once` in all headers
- Mark const-correct member functions with `const`
- Use `int64_t` for energy accumulation to prevent overflow
- Prefer header-only definitions for small POD structs

### Debug Logging
- Debug output is **compile-time optional** via CMake flag `-DENABLE_DEBUG_OUTPUT=ON`
- When enabled, use `DEBUG_LOG(module, msg)` macro (output goes to stderr)
- Runtime control via `Debug::setOutputEnabled(bool)` or `--debug-output` CLI flag
- Always wrap debug code in `#ifdef DEBUG_OUTPUT` to ensure zero overhead when disabled

```cpp
DEBUG_LOG("SA", "Iteration " << iter << ", Energy: " << energy);
```

### Simulated Annealing Implementation
- **Always** call `refreshState()` after significant state changes (adding/removing nodes)
- **Never** perform Raylib/ImGui calls inside the SA loop (separation of concerns)
- Use `stateMutex`/`shared_mutex` when accessing shared state in MT mode
- Track `bestValidState` (overlap=0, OOB=0, unrouted=0) separately from `bestState`
- Prefer local perturbations (Move, Swap, Rotate) over global resets

### Port and Routing
- Use `getWorldPorts()` for coordinate translation (handles rotation and translation)
- Use `getW()` and `getH()` instead of hardcoded dimensions (handles rotation)
- During SA, prefer simplified Manhattan distance over full A* routing (performance)
- Run full `Router::routeAll()` when SA stops or user interacts

### JSON Serialization
- Use `NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE` for all serializable types
- Add new fields to `BlueprintParser.cpp`, not in individual headers
- Never break backward compatibility with existing `layout.json` format

### GUI Architecture
- GUI actions in `ImGuiLayer` only set `request*` flags
- Actual logic executes in `main.cpp` loop or optimizer classes
- Use `CELL_SIZE` constant for grid-to-screen conversions
- Integrate new widgets into existing control panel, avoid creating new windows

### Thread Safety (MT-SA)
- Port pair cache and spatial structures must be thread-local or protected
- Use atomic flags for thread coordination (`isRunning`, `shouldStop`)
- Exchange states between threads periodically to maintain diversity
- Each thread has independent RNG state

### Data Access Patterns
- Game data (facilities, recipes, items) accessed via `GameData::instance()` singleton
- Never modify `FacilityType` or `Recipe` at runtime (immutable definitions)
- Layout state lives in `CompactorSA::LayoutState` or `workingNodes` vector

## Dependencies

### External Libraries (managed via CMake FetchContent)
- **Raylib**: Graphics and windowing (pre-compiled from `vendor/raylib_lib/`)
- **Dear ImGui** (docking branch): UI framework
- **rlImGui**: Raylib-ImGui integration
- **nlohmann-json**: JSON parsing/serialization

### System Requirements
- C++17 compiler
- CMake 3.20+
- Linux: `pthread`, `dl`, `m` (linked automatically)

## Common Tasks

### Adding a new penalty term
1. Add weight to `CompactorSA::SAConfig`
2. Add penalty value to `LayoutState` struct
3. Implement calculation in `StateHelpers.*` or `CompactorSA.*`
4. Add incremental delta calculation to `Delta` struct
5. Update `refreshState()` to compute initial value
6. Add to energy function in `computeEnergy()`

### Adding a new perturbation type
1. Add enum value to perturbation type list
2. Implement perturbation logic in `perturbRandom()`
3. Implement delta calculation for affected penalties
4. Add rollback logic if needed

### Debugging optimization issues
1. Enable debug output: `cmake -B build -DENABLE_DEBUG_OUTPUT=ON && cmake --build build -j`
2. Run with `--debug-output` flag
3. Add `DEBUG_LOG("MODULE", "message")` statements
4. Check energy breakdown: `curWireLen`, `curOverlap`, `curOOB`, etc.
5. Visualize in GUI mode to inspect placement

### Adding new CLI arguments
1. Add field to `CLI::Arguments` struct
2. Update `parseArguments()` in `Arguments.cpp`
3. Add to `printHelp()` output
4. Use in `HeadlessRunner` or `GuiRunner`

## Performance Considerations

- Integer arithmetic is used for all penalty calculations (scaled by 1000)
- Port pair selection is cached per net to avoid O(P²) recalculation
- Incremental delta updates prevent full state recalculation
- Routing during SA uses simplified Manhattan distance (flag: `useSimplifiedWireLength`)
- Multi-threading available via `--threads N` for large layouts
- Debug output has zero overhead when `ENABLE_DEBUG_OUTPUT` is not defined

## Notes for AI Assistants

### When modifying optimization logic
- Verify integer overflow safety (use `int64_t` for energy)
- Maintain delta calculation consistency with full state refresh
- Test both single-threaded and multi-threaded modes
- Ensure incremental updates match full recalculation

### When adding features
- Follow separation: GUI sets flags → main loop processes → optimizer executes
- Add debug logging for new algorithms/features
- Update this file if adding new build commands or major architecture changes
- Check `CONTRIBUTING.md` and `docs/file_summaries.md` for repository conventions and file map

### Existing agent documentation
This project has extensive agent documentation in:
- `.github/copilot-instructions.md`: Primary technical guide for Copilot agents in this repository
- `docs/file_summaries.md`: File-by-file descriptions
- `docs/doxygen_guide.md`: API documentation generation workflow
- `README.md`: User-facing overview, build/run, validation, and release packaging
- `CONTRIBUTING.md`: Contribution process, issue templates, commits, and code of conduct link
