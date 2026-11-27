# Endfield Factory Optimizer

Factory layout optimizer for **Arknights: Endfield** blueprints, with GUI and headless modes.

## Key features

- Simulated Annealing (single-threaded and multi-threaded) for layout optimization
- Optional LP compaction and A* routing refinement
- GUI mode for interactive iteration and headless mode for automation/CI
- JSON import/export pipeline for layout persistence
- Logistics validation script for regression-style scenario checks

## Quick start

### Build (Release)
```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

### Build (Debug)
```bash
cmake -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j
```

### Build (Headless-only, no Raylib/OpenGL dependencies)
```bash
cmake -B build-headless -DCMAKE_BUILD_TYPE=Release -DBUILD_NATIVE_GUI=OFF
cmake --build build-headless -j
```

### Build & Run Web GUI (TypeScript + WebAssembly)
Requires [Emscripten SDK (`emsdk`)](https://emscripten.org/) and Node.js 20+:
```bash
# 1. Compile C++ optimizer core to WebAssembly (outputs to web/src/wasm/generated/)
emcmake cmake -B build-wasm -DCMAKE_BUILD_TYPE=Release
cmake --build build-wasm -j

# 2. Run web dev server or production build
cd web
npm install
npm run dev
# npm run build
```

Optional pthreads MT-SA build (requires COOP/COEP HTTP headers):
```bash
emcmake cmake -B build-wasm -DCMAKE_BUILD_TYPE=Release -DENABLE_WASM_THREADS=ON
cmake --build build-wasm -j
```

### Run
```bash
# Native GUI mode
./build/Endfield_Factory_Optimizer

# Headless optimization
./build/Endfield_Factory_Optimizer --headless --input layout.json --output result.json
```

## Validation

Run the WASM smoke test and timed optimization benchmarks (checks layout validity, bounding box size against `benchmarks/cases.json`, and optional native CLI round-trip compatibility):

```bash
cd web
npm run test:wasm
npm run benchmark -- --native-cli ../build-headless/Endfield_Factory_Optimizer
```

For native logistics validation:

```bash
./test_logistics_module.sh
```

## Release notes

### Linux package (tar.gz)
```bash
tar czvf Endfield_Factory_Optimizer-vX.Y.Z-linux.tar.gz \
  build/Endfield_Factory_Optimizer data/ README.md LICENSE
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

- **[Contributing Guide](CONTRIBUTING.md)** - Commits, code style, and git worktree workflow
- **[Code of Conduct](CODE_OF_CONDUCT.md)** - Community standards and expected behavior
- **[File Summaries](docs/file_summaries.md)** - Overview of project files
- **[Doxygen Guide](docs/doxygen_guide.md)** - API documentation generation
- **[Agents Guide](docs/agents.md)** - Technical guide for AI agents

Generate API docs:
```bash
./generate_docs.sh
```

Then open `docs/doxygen/html/index.html`.

## License

This project is licensed under the **MIT License**.  
See [LICENSE](LICENSE) for the full text and reuse terms.
