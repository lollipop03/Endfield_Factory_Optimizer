# Changelog

All notable changes to **Endfield Factory Optimizer** will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).
Release tags use `v<GAME_MAJOR>.<GAME_MINOR>.<PATCH>` synced with the bundled *Arknights: Endfield* game version (`MAJOR.MINOR` tracks the game version; `PATCH` tracks optimizer releases for that game version; pre-releases use suffixes such as `-alpha`, `-beta`, or `-rc.1`).

## [Unreleased]

## [1.5.1] - 2026-12-26

### Added
- **Opt-in automatic Electric/Xiranite Pylon management (`autoManagePylons`, default `false`) (#64)**: Added `PylonManager` with pre-SA starvation bootstrap, post-SA starvation repair, and compaction-time excess pylon pruning & `2×2` set-cover consolidation (preserving pinned pylons, region legality, and Undo/Reset fidelity), wired across CLI (`--auto-pylons` / `--no-auto-pylons`), WASM, Web GUI (5 locales), and legacy native GUI.
- **Multi-threaded SA (MT-SA) in WASM Web GUI (#71)**: Added `SharedArrayBuffer`/COOP-COEP threaded WASM build (`endfield_wasm_threads`) with automatic single-threaded fallback and thread-count control.
- **Recipe-based & large AIC starter presets and tighter benchmark baselines (#65, #69)**: Added recipe-verified starter/large AIC layouts and tightened PR-calibrated benchmark gates.
- **Depot IO symmetry and Wolong Bus Port mobility in SA (#73)**: Allowed SA moves to exploit depot IO symmetry and relocate Wolong bus ports.
- **Web GUI seed/budget/progress/Pareto frontier controls & local HTTP refine server (#82, #83)**: Added `RemoteRefineClient`, zero-dependency loopback-only `scripts/refine-server.mjs` with `npm run test:refine-server`, non-dominated Pareto frontier tracking, and localized 5-locale Web GUI controls.
- **Opt-in SA/CLI flags & router exit-failure taxonomy diagnostics (#76, #77, #78, #85, #87)**: Added `--seed`, `--budget-ms`, `--port-exit-guard`, and `--exit-aware-proposals` plus split router exit-failure reasons and E3 diagnostics.
- **Optimization roadmap, spike log, scaling benchmark & workflow rules (#66, #74, #79, #80)**: Added canonical `docs/optimization-roadmap.md`, `docs/v100-spike-log.md`, `ScalingBenchmark`, and `AGENTS.md`.

### Changed
- **Headless CLI `--strict` export gate is now default-on (#75, #84, #86)**: Bare `--headless` runs verify the exact post-`buildExportLayout()` output and exit `2` without writing on hard-constraint violations; pass `--allow-invalid` to opt out (last flag wins).
- **SA/router/LP throughput & default tuning (#70, #72, #81)**: Adjusted SA defaults, added live/failed route visualization during optimization, eliminated SA placement validation bottleneck, unlocked auto-shrink with failure cooldown, added cluster `Rotate90`, and added LP route-reuse fast path.

### Fixed
- **Wolong bus spanning, port legend & 0-gap water entry (#68, #72)**: Allowed Wolong depot loaders/unloaders to span multiple bus nodes, added a collapsible canvas port legend, and enabled 0-gap exterior water entry.
- **Phase 0 engine & WASM correctness (#75, #80)**: Recomputed power/IO/overlap/OOB/unrouted metrics on the LP commit path, stopped counting unrouted nets when routing is unscored (`epsilon <= 0`), unified explicit 32-port mask refusal across `RouterInternal` and `IncrementalRouter`, and added ST WASM `-sMAXIMUM_MEMORY` & worker export guards.
- **CI benchmark stability (#67)**: Recalibrated stochastic CI benchmark baselines and Wolong cooling budgets.

## [1.5.0] - 2026-12-06

### Added
- **Wolong (Wuling) factory logic (#49)**: Dual-region mode (`valley_iv` / `wolong`), Depot Bus + Section attachment constraints, exterior Fluid Pump / Gas Extractor water-side rules, and Underground Conduit manifolds.
- **Dual-layer water-pipe transport & v1.5 game data (#47)**: Separate belt/pipe occupancy layers in the A* router, pipe junctions/bridges, and updated `data/*.json` sync script (`scripts/sync_game_data.py`).
- **Multi-Source/Target A* & incremental SA routing (#48)**: Unified multi-port A* search, 3-stage dependency-based `IncrementalRoutingState` with O(affected cells) undo rollback, adaptive fail-first ordering, and `endfield_router_bench` microbenchmark.
- **Constraint-aware mixed difference-constraint LP compaction (#45)**: Fast in-progress compaction during SA auto-shrink and multi-stage post-SA final compaction with bounded empty-line folding (`CompactorLP` + `CompactorLPTests`).
- **TypeScript + WebAssembly Web GUI & timed benchmarks (#43, #44)**: Layered `web/` React + TypeScript + HTML5 Canvas frontend, Emscripten `endfield_wasm` Web Worker backend, WASM smoke test (`npm run test:wasm`), and timed optimization benchmark suite (`npm run benchmark:full`).
- **C++ Sanitizers & 32–50 facility native scale benchmarks (#51)**: `ENABLE_SANITIZER` CMake option (`asan` / `tsan`), `headless-asan` / `headless-tsan` presets, 4-thread `CompactorMT` concurrency stress test, and native ST vs. MT-SA scale benchmarks (`npm run benchmark:scale`).
- **Developer tooling & frontend tests (#52)**: Root `.clang-format`, shared value-printing C++ assertions (`tests/engine/TestAssert.h`), ESLint flat config (`npm run web:lint`), and Vitest unit tests (`npm run web:test`) for pure TypeScript geometry/state helpers.
- **Multi-language localization support (`en`, `ko`, `ja`, `zh-Hans`, `zh-Hant`) (#54, closes #12)**: Separated display names out of `data/facilities.json` and `data/items.json` into uppercase-ID-keyed `data/lang/*.json` tables, added `GameData` locale loading and WASM catalog export, and localized the Web GUI (sidebar, facilities search, canvas labels, HUD, and language switcher).
- **Facility artwork rendering on Web GUI canvas & sidebar (#55, closes #10)**: Added 50 in-game uppercase-ID facility PNG icons under `web/public/images/facilities/` (synced via `scripts/sync_game_data.py --sync-images` from `enkad.enka.network` and `JamboChen/endfield-calc`), lazy HTML5 Canvas image cache (`facilityImages.ts`) with aspect-fitted artwork and compact label overlays, drag-preview artwork, and sidebar thumbnails.
- **GitHub Pages deployment, starter presets, shareable URLs & PNG export (#58)**: Added a `deploy-pages` job to `.github/workflows/web-wasm.yml`, 3 built-in Valley IV / Wolong starter presets (`starterPresets.ts`), compressed `#layout=...` URL hash sharing (`layoutShare.ts`), and HiDPI blueprint PNG export (`exportPng.ts`) localized across all 5 languages.
- **Visual constraint diagnostics on canvas (#59)**: Added `OptimizerGeometry::analyzeLayoutDiagnostics()` in C++ (`ConstraintGeometry`), exposed per-node/per-net diagnostics via `WasmBindings::getStateJson()`, replaced the duplicated client-side Wolong bus BFS in `renderer.ts`, and rendered facility issue badges, dashed unrouted-net markers, and a localized interactive diagnostics HUD on the canvas.
- **Pin / Lock facilities (`pinned` flag) (#60)**: Added backward-compatible `FacilityNode::pinned` JSON serialization, locked pinned facilities across SA perturbations, auto-shrink, 1D LP compaction, and empty-line folding, exposed `setFacilityPinned()` in `OptimizerSession` / WASM worker bridge, and added canvas `PIN` badges plus a `P` hotkey and HUD toggle button localized in all 5 languages.
- **Fan-project notices, third-party attributions & Web GUI About/Credits modal (#61)**: Added `THIRD_PARTY_NOTICES.md` (included in multi-platform release packages), expanded `README.md` disclaimer/warnings/acknowledgements (including Vales-Alonso et al. 2003 and open-source C++/Web dependencies), added a subtle localized sidebar footer + About/Credits & Disclaimer modal across all 5 languages in the Web GUI (`web/index.html`, `Sidebar.tsx`, `AboutModal.tsx`, `i18n.ts`), added a matching 2-line notice to the legacy native ImGui panel, and ignored root `/package-lock.json` and `/node_modules/` in `.gitignore`.

### Changed
- Pinned all FetchContent and CI dependencies (`nlohmann/json` SHA-256, Dear ImGui `v1.92.9b-docking`, `rlImGui` commit, `emsdk` `7.0.1`) and enabled `-Wall -Wextra` (`/W4`) warnings on engine/test targets (#50).
- Unified CLI and GUI optimizer session lifecycle and defaults via `OptimizerHelpers::OptimizerSession` (#42).
- Consolidated repository layout into `engine/`, `web/`, `data/`, `tests/`, `scripts/`, and `docs/` (#44, #46).
- Split large optimizer implementation files (`Router`, `CompactorLP`, `CompactorSA`, `StateHelpers`, and `ConstraintGeometry`) into smaller single-responsibility translation units with no public API changes (#53).

### Fixed
- Acquired `std::shared_lock<std::shared_mutex>` in `CompactorSA::hasBestValidState()` to eliminate data races under `CompactorMT` (#51).
- Switched `OptimizerSession::updateRoutes()` to `AdaptiveFailFirst` and preserved verified SA routes during `applyLPAndFinalize()` so tight layouts do not regress on finalization (#51).
- Made A* open-heap tie-breaking deterministic across platforms and restored net port assignments on LP revert (#50).

## [1.0.0-b] - 2026-04-13

### Added
- Native C++17 factory layout optimizer with single-threaded (`CompactorSA`) and multi-threaded (`CompactorMT`) Simulated Annealing, A* orthogonal routing, auto-shrink, and JSON layout import/export.
- Interactive Raylib + Dear ImGui native desktop GUI and `--headless` CLI mode.
- Multi-platform GitHub Actions CI/CD release workflow (Linux, Windows, macOS) and Doxygen API documentation setup (#33, #35, #36).
- Sub PAC custom port orientation mapping (#32).
