# Endfield Factory Optimizer

Factory layout optimizer for **Arknights: Endfield** blueprints, with a WebAssembly browser GUI and headless C++17 CLI.

## Features

- **Optimization**: Single-threaded (`CompactorSA`) and multi-threaded (`CompactorMT`) Simulated Annealing, constraint-aware LP compaction (`CompactorLP`), and dual-layer A* belt/pipe routing (`Router`).
- **Regions & Transport**: Valley IV (N/W Depot IO lines) and Wolong / Wuling (Depot Bus graph, exterior water docking, water/gas pipes, underground conduits).
- **Web GUI**: Interactive React + TypeScript + HTML5 Canvas editor powered by an Emscripten WASM Web Worker, with 50 in-game facility PNG icons, 5 UI/game languages (`EN`, `한국어`, `日本語`, `简体中文`, `繁體中文`), on-canvas constraint diagnostics, facility pinning (`P`), built-in starter examples, shareable URL links (`#layout=...`), and PNG blueprint export.
- **Automation**: Headless JSON import/export CLI, C++ unit/sanitizer suites, WASM smoke tests, and timed benchmarks.

## Quick Start

### Web GUI (Emscripten SDK + Node.js 22+)
```bash
npm run build:wasm:all    # builds ST + pthreads WASM modules (or build:wasm for ST only)
npm run web:install
npm run web:dev           # or npm run web:build
```

### Headless CLI (C++17 + CMake 3.20+)
```bash
npm run build:cli
./build/headless/Endfield_Factory_Optimizer --headless --input layout.json --output result.json
```

Optional legacy desktop GUI (Raylib + Dear ImGui): `npm run build:native-gui` → `./build/native-gui/Endfield_Factory_Optimizer`.

## Validation & Docs

All build, test, lint, and benchmark commands are defined in [package.json](package.json):

```bash
npm run check:data        # Validate data/*.json, data/lang/*.json, and facility PNG icons
npm run test:engine       # C++ unit tests (use test:asan / test:tsan for sanitizers)
npm run test:wasm         # WASM + embedded data & asset smoke test
npm run web:lint && npm run web:test && npm run web:typecheck && npm run web:build
npm run benchmark:full    # Timed WASM + native CLI round-trip benchmarks
npm run benchmark:scale   # 32–50 facility native ST vs. MT-SA benchmarks
```

- **API Docs**: Run `npm run docs:generate` (requires `doxygen`, optional `graphviz`) and open `docs/doxygen/html/index.html`.
- **Web Deployment**: Pushes to `main` automatically publish `web/dist` via `.github/workflows/web-wasm.yml` (`deploy-pages` job; enable **Settings → Pages → Source: GitHub Actions**).
- **Releases**: Versions follow `v<GAME_MAJOR>.<GAME_MINOR>.<PATCH>` synced with the bundled *Arknights: Endfield* game version (e.g., `v1.5.0`). Pushing a `v*` tag triggers `.github/workflows/cmake-multi-platform.yml` for Linux, Windows, and macOS packages.
- **Project Docs**: [CHANGELOG.md](CHANGELOG.md) · [CONTRIBUTING.md](CONTRIBUTING.md) · [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md) · [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)

## Disclaimer

- This is an **unofficial, non-commercial fan-made project** and is **not affiliated with, endorsed by, sponsored by, or associated with Hypergryph or Gryphline**.
- All *Arknights: Endfield* game data, facility icons, names, and trademarks belong to **Hypergryph / Gryphline**.
- Bundled game tables reflect community **v1.5** data and may lag behind or differ from live game patches; optimization layouts are heuristic and provided **as-is** without warranty.
- Rights holders or upstream maintainers may open an issue on this repository to request prompt removal or adjustment of any included asset or table.

## Data Sources & Acknowledgements

- **Game data & facility icons** (`data/`, `web/public/images/facilities/`, synced via `scripts/sync_game_data.py`):
  - [EnKAD (`enkad.enka.network`)](https://enkad.enka.network/) — in-game facility PNG icons.
  - [`JamboChen/endfield-calc`](https://github.com/JamboChen/endfield-calc) — items, recipes, locales, and fallback facility icon (MIT License).
  - [`rmxlinux/EndfieldData`](https://github.com/rmxlinux/EndfieldData) — building, logistics, power, and i18n tables (no upstream repository license declared).
- **Open-source libraries & toolchains**: Thanks to [`nlohmann/json`](https://github.com/nlohmann/json), [Emscripten](https://emscripten.org/), [React](https://react.dev/), [Vite](https://vite.dev/), and (for the optional legacy desktop GUI) [`raylib`](https://github.com/raysan5/raylib), [`Dear ImGui`](https://github.com/ocornut/imgui), and [`rlImGui`](https://github.com/raylib-extras/rlImGui).
- **Algorithm reference**: The multi-threaded cooperative Simulated Annealing (`CompactorMT`) exchange strategy is adapted from Vales-Alonso et al. (2003), *"A parallel optimization approach for controlling allele diversity in conservation schemes,"* *Mathematical Biosciences*, 183(2), 161–173.

## License

- Original source code is licensed under the [MIT License](LICENSE).
- See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for third-party library licenses and upstream data notices.
