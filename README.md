# Endfield Factory Optimizer

Factory layout optimizer for **Arknights: Endfield** blueprints, with GUI and headless modes.

## Key features

- Simulated Annealing (single-threaded and multi-threaded) for layout optimization
- Optional LP compaction and A* routing refinement
- GUI mode for interactive iteration and headless mode for automation/CI
- JSON import/export pipeline for layout persistence
- Automated C++ engine unit tests, WASM smoke tests, and timed optimization benchmarks

## Quick start

### Build (Native Desktop GUI + CLI, Release)
```bash
cmake --preset native-gui
cmake --build --preset native-gui -j
```

### Build (Debug with verbose logging)
```bash
cmake --preset debug
cmake --build --preset debug -j
```

### Build (Headless CLI only, no Raylib/OpenGL dependencies)
```bash
cmake --preset headless
cmake --build --preset headless -j
# or: npm run build:cli
```

### Build & Run Web GUI (TypeScript + WebAssembly)
Requires [Emscripten SDK (`emsdk`)](https://emscripten.org/) and Node.js 20+:
```bash
# 1. Compile C++ optimizer core to WebAssembly (outputs to web/generated/wasm/)
npm run build:wasm

# 2. Install web dependencies and run dev server or production build
npm run web:install
npm run web:dev
# npm run web:build
```

Optional pthreads MT-SA build (requires COOP/COEP HTTP headers):
```bash
npm run build:wasm:threads
```

### Run
```bash
# Native GUI mode
./build/native-gui/Endfield_Factory_Optimizer

# Headless optimization
./build/headless/Endfield_Factory_Optimizer --headless --input layout.json --output result.json
```

## Validation

Run the C++ engine unit tests, sanitizer suites (ASan+UBSan and TSan), WASM smoke test, timed optimization benchmarks (`tests/benchmarks/cases.json`), and native CLI large-scale ST vs. MT-SA benchmarks (`tests/benchmarks/scale-cases.json`, 32–50 facilities):

```bash
npm run test:engine
npm run test:asan
npm run test:tsan
npm run test:wasm
npm run web:lint
npm run web:test
npm run benchmark:full
npm run benchmark:scale
```

## Release notes

### Linux package (tar.gz)
```bash
# Use build/headless/Endfield_Factory_Optimizer for a headless-only package
tar czvf Endfield_Factory_Optimizer-vX.Y.Z-linux.tar.gz \
  build/native-gui/Endfield_Factory_Optimizer data/ README.md LICENSE
```

### Windows executable (.exe)
Build on Windows (recommended) or cross-compile with `mingw-w64`, then package:

```bash
zip -r Endfield_Factory_Optimizer-vX.Y.Z-windows.zip \
  Endfield_Factory_Optimizer.exe data/ README.md LICENSE
```

### Automated multi-platform releases (GitHub Actions)
The workflow **`.github/workflows/cmake-multi-platform.yml`** builds Linux, Windows (`.exe`), and macOS artifacts automatically.

Create and push a version tag to publish release assets:

```bash
git tag vX.Y.Z
git push origin vX.Y.Z
```

## Documentation

- **[Changelog](CHANGELOG.md)** - Release history and Semantic Versioning policy
- **[Contributing Guide](CONTRIBUTING.md)** - Commits, code style, and pull request checklist
- **[Code of Conduct](CODE_OF_CONDUCT.md)** - Community standards and expected behavior
- **[File Summaries](docs/file_summaries.md)** - Overview of project files
- **[Doxygen Guide](docs/doxygen_guide.md)** - API documentation generation

Generate API docs:
```bash
npm run docs:generate
# or: ./docs/generate_docs.sh
```

Then open `docs/doxygen/html/index.html`.

## Data Sources & Disclaimer

- Static game data in `data/` (`facilities.json`, `items.json`, `recipes.json`, `lang/*.json`) and isometric facility PNG icons in `web/public/images/facilities/` are synchronized via `scripts/sync_game_data.py` from community sources [`EnKAD (enkad.enka.network)`](https://enkad.enka.network/) (facility PNG icons), [`JamboChen/endfield-calc`](https://github.com/JamboChen/endfield-calc) (items, recipes, locales, fallback facility PNGs — MIT License), and [`rmxlinux/EndfieldData`](https://github.com/rmxlinux/EndfieldData) (facility, logistics, power, and i18n tables — no upstream repository license declared). Validate local data and asset integrity with `python3 scripts/sync_game_data.py --check`.
- This repository's MIT License applies to the original source code; underlying *Arknights: Endfield* game data, names, and trademarks belong to Hypergryph / Gryphline. This is an **unofficial fan-made project** and is not affiliated with, endorsed by, or associated with Hypergryph or Gryphline.

## License

This project is licensed under the **MIT License**.  
See [LICENSE](LICENSE) for the full text and reuse terms.
