# Endfield Factory Optimizer

Factory layout optimizer for **Arknights: Endfield** blueprints, with a WebAssembly browser GUI and headless C++17 CLI.

## Features

- **Optimization**: Single-threaded (`CompactorSA`) and multi-threaded (`CompactorMT`) Simulated Annealing, constraint-aware LP compaction (`CompactorLP`), and dual-layer A* belt/pipe routing (`Router`).
- **Regions & Transport**: Valley IV (N/W Depot IO lines) and Wolong / Wuling (Depot Bus graph, exterior water docking, water/gas pipes, underground conduits).
- **Web GUI**: Interactive React + TypeScript + HTML5 Canvas editor powered by an Emscripten WASM Web Worker, with 50 official facility PNG icons, 5 UI/game languages (`EN`, `한국어`, `日本語`, `简体中文`, `繁體中文`), on-canvas constraint diagnostics, facility pinning (`P`), built-in starter examples, shareable URL links (`#layout=...`), and PNG blueprint export.
- **Automation**: Headless JSON import/export CLI, C++ unit/sanitizer suites, WASM smoke tests, and timed benchmarks.

## Quick Start

### Web GUI (Emscripten SDK + Node.js 22+)
```bash
npm run build:wasm        # or npm run build:wasm:threads (requires COOP/COEP headers)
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
- **Releases**: Pushing a `vX.Y.Z` tag triggers `.github/workflows/cmake-multi-platform.yml` for Linux, Windows, and macOS packages.
- **Project Docs**: [CHANGELOG.md](CHANGELOG.md) · [CONTRIBUTING.md](CONTRIBUTING.md) · [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md)

## Data Sources & License

- Game tables (`data/`) and facility PNG icons (`web/public/images/facilities/`) are synced via `scripts/sync_game_data.py` from [EnKAD (`enkad.enka.network`)](https://enkad.enka.network/) (facility PNG icons), [`JamboChen/endfield-calc`](https://github.com/JamboChen/endfield-calc) (items, recipes, locales, fallback PNG — MIT License), and [`rmxlinux/EndfieldData`](https://github.com/rmxlinux/EndfieldData) (building, logistics, power, and i18n tables — no upstream license declared).
- Source code is licensed under the [MIT License](LICENSE). *Arknights: Endfield* game data, icons, names, and trademarks belong to Hypergryph / Gryphline. This is an **unofficial fan-made project**.
