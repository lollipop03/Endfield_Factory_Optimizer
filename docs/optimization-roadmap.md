# Endfield Factory Optimizer — Optimization Roadmap

**Last verified:** `b55a89b` (2026-12-26) · **Status:** Single canonical roadmap replacing the legacy dual plans.
**Evidence log:** Append-only benchmark and spike records live in [v100-spike-log.md](v100-spike-log.md).

**Status badges:** `[SHIPPED @sha]` · `[PARTIAL @sha]` · `[OPEN]` · `[DEFERRED: gate]` · `[CUT: reason]`
**Update rule:** Any PR touching `engine/`, `web/src/engine/`, `tests/benchmarks/`, or `scripts/sync_game_data.py` updates the matching badge/evidence below (or notes no roadmap impact). Never embed volatile host specs in this file; record host CPU/RAM per run inside [v100-spike-log.md](v100-spike-log.md).

---

## 1. Summary, Runtime Split & Invariants

The engine already ships reusable A* workspaces, `MultiSourceTarget` port search, incremental routing, dual-layer belt/pipe occupancy, LP compaction, pylon management, pinning, MT-SA, CLI `--strict`/`--seed`, failure-reason taxonomy, adaptive MOVE radius, connected-cluster rigid translation, and opt-in placement port-exit guarding. **Do not fund `V≈100` architectural rewrites yet.** Finish residual correctness/export safety and WASM guards, build honest measurement/replay gates, and require a player-derived tightly coupled fixture to fail the unmodified engine before funding hierarchy, negotiation, or cluster machinery.

```text
Interactive browser WASM (seconds, ST default)       Native CLI deep refine (minutes)
- ST memory ceiling + worker queue + export guard  - --strict / --seed / --budget-ms
- Seeded runs, progress phase/percent              - --benchmark-json, replay, E2 profiling
- Atomic best-valid checkpoint/resume              - Final exact verifyRouting + export
                        \                          /
                         +--- OptimizerSession ---+
                                      |
              Zero-dependency C++17 engine (native + WASM + pthreads)
```

**Hard invariants (survive every phase):**
- Zero external dependencies in `engine/` (no OR-Tools, METIS, or KaHIP in `engine/`, CI-required paths, or WASM).
- Exact integer energy and `layout.json` import/export backward compatibility.
- Dual independent conveyor/pipe layers, free perpendicular crossings, 180° U-turn ban, port item locks, bus/water/conduit/IO attachment rules; `CellState` carries occupancy only (no flow field).
- Determinism contract: seeded **ST** must match exported `(area, energy, sorted route set)` (extend to full layout hash once tested); **MT** guarantees counters/ranges only (scheduling depends on sync interleaving), with explicit thread pinning rather than implicit `hardware_concurrency()` assumptions.

---

## 2. Shipped vs Open Baseline (`HEAD 309aab0`)

| Area / Item | Status | Evidence at `HEAD` |
|---|---|---|
| Reusable A* workspace + `MultiSourceTarget` port search | `[SHIPPED]` | `engine/src/optimizer/Router.h`, `RouterInternal.h` |
| Dual-layer belt/pipe occupancy + LP difference constraints | `[SHIPPED]` | `RouterVerify.cpp`, `CompactorLP*.cpp` |
| Default-on `--strict` exit-2 gate (`--allow-invalid` opt-out) | `[SHIPPED (PR #84)]` | `Arguments.h:47`, `HeadlessRunner.cpp:162-190`; runs post-`buildExportLayout()` (`StateHelpers.cpp:417-431`) |
| LP commit power/IO penalty recompute | `[PARTIAL @62fd512]` | `CompactorSA.cpp:605-614`; `curOverlap`/`curOOB`/`curUnrouted` still hard-zeroed (`:631-635`) |
| 32-port limit (kill path, not `PortBitSet`) | `[PARTIAL @62fd512]` | `kMaxPortMaskBits=32` (`Router.h:245`), `sync_game_data.py:430-438`; `RouterInternal.h:331,510` still truncates |
| CLI `--seed` plumbing (ST deterministic; MT `baseSeed+i`) | `[SHIPPED @d94d354]` | `Arguments.cpp:124-133`, `StateHelpers.cpp:457,481-483`, `CompactorMT.cpp:57-65`; no determinism ctest or WASM seed |
| `RouteFailReason` taxonomy + E3 exit split | `[SHIPPED @a84c67a]` | `Router.h:16-25`, `tests/benchmarks/ScalingBenchmark.cpp` |
| `Defaults::GUI_MAX_GRID_SIZE = 100` (single-sourced to web) | `[SHIPPED @d94d354]` | `StateHelpers.h:30`, `WasmBindings.cpp:195`, `web/src/features/sidebar/ControlsTab.tsx:74-75` |
| Temp-adaptive MOVE radius + connected-cluster rigid translation | `[SHIPPED @d94d354]` | `CompactorSAPerturb.cpp:428-683,1024-1035` (2–6 nodes, 6% budget, no `Rotate90`) |
| Opt-in `portExitGuardMode` (`Off` default) + Stage-3 backup hardening | `[SHIPPED @309aab0]` | `CompactorSA.h:68`, `ConstraintGeometry.cpp:506-662`, `IncrementalRouter.cpp:1041-1053` |
| `maxMedianTimeMsByMode` CI gate (`required: true`, 5 cases) | `[SHIPPED]` | `tests/benchmarks/scale-cases.json:7,13,101,107,196,202,320,326,459,465`; `run-scale-benchmarks.mjs:279-291` |
| MT-SA opt-in in both GUIs + CLI (`--threads 0` default) | `[SHIPPED]` | `ControlsTab.tsx:310-334`, `ImGuiLayer.cpp:164-173`, `Arguments.h:51`; `DEFAULT_GUI_THREADS=4` is a slider default |
| `OptimizerBackend` seam + COOP/COEP + MT→ST fallback | `[SHIPPED]` | `web/src/engine/backend.ts:15-47`, `optimizer.worker.ts:35-53`, `web/public/coi-serviceworker.js` |
| `enableAdaptiveExpansion` option | `[PARTIAL @d94d354]` | `Router.h:334-336`, `IncrementalRouter.cpp:666`; unwired from CLI/WASM and ignored by `matchesConfig` (`:369-377`) |
| `incrementalPortScarcity` ordering (opt-in, default off) | `[SHIPPED @a84c67a]` | `Router.h:337`, `IncrementalRouter.cpp:77-140` (mixed on `wolong_aic_wuling_53`) |

---

## 3. Verified Data & Empirical Ground Truth (`HEAD 309aab0`)

Measured directly from `data/*.json` and committed benchmark layouts:

- **Catalog census:** `210` items, `320` recipes, `50` facilities (`19` with recipes), `167` items both produced and consumed. No capacity, throughput, or rate fields exist in `data/facilities.json` (`craftingTime` lives in `data/recipes.json:17`).
- **Port maxima:** `14` inputs / `20` total (`SP_HUB`/`SUB_HUB`), `7` outputs (`ITEM_PORT_DISMANTLER_1`: 6 conveyor + 1 water pipe) (`data/facilities.json:622,1636,1767`). All shipped data is well under `kMaxPortMaskBits=32`.
- **Graph cyclicity (not a DAG):**
  - **Item graph:** `84` total SCCs (`75` singletons), `9` non-trivial SCCs (`119` + eight 2-item pairs).
  - **Recipe graph:** `9` non-trivial SCCs (`218` across `16` facilities — `75` dismantler, `75` filling, `68` others — plus `8` pairs: **4** `PLANTER↔SEEDCOLLECTOR`, **3** `FURNACE↔GRINDER`, **1** intra-facility `PHASE_TRANS_2`). Condensation depth: `10` edges / `11` tiers (item DAG: `8` edges / `9` tiers).
  - **Excluding dismantlers does not yield a DAG:** `245` recipes remain with `11` non-trivial SCCs (`49, 6, 9×2`).
  - **Do not use `167/217/60/41`:** the `167` produced-and-consumed items induce `283` undirected edges, `19` bridges, and `17` articulations.
- **Scale fixture connectivity:** `valley_megafactory_50` is synthetic (`[9,9,7,7,7]` + 11 isolates). Real presets are single connected components: `valley_aic_battery_capsule_50` (`42` active, biconnected block `22`), `wolong_aic_wuling_53` (`44` active, block `32`). SP-hub removal leaves `41` / `43` nodes (`[43,43]` on `v100`); degree≥4 removal leaves max `12` / `13` (`[13,13]` on `v100`) with remaining pieces of size `2–5`.
- **Benchmark caveats (full chronicle in [v100-spike-log.md](v100-spike-log.md)):**
  - Largest CI-gated case is `53` nodes / `55` nets (`scale-cases.json`); largest WASM case is `22` nodes / `20` nets (`cases.json`). `wolong_coupled_v100` (`required: false`) clones `wuling_53` twice with **2/110 cross-module nets (1.8%)**, **9 empty footprint rows** (`43..51`; `12` unused origin rows `40..51`), `maxMedianArea=6000 > 5,280` initial grid, and `trials: 3` reusing `seed: 12345`.
  - E3's `~60%` placement-blocked exit share vs `~10–13%` route contention came from `commitEvery=0` rollback-only uniform `±2` single-node moves with penalty weights `0`. It argues against funding negotiation-first work, but cannot be extrapolated directly to evolving SA trajectories.

---

## 4. Phased Roadmap

### Phase 0 — Now: Residual Correctness, Export Contract & WASM Safety

| Item | Badge | Seam / Evidence | Gate / Kill |
|---|---|---|---|
| Export-time strict contract: (1) validate post-`buildExportLayout()` output before writing, (2) add `--allow-invalid`, (3) update both runners (`run-benchmarks.mjs:52-56`, `run-scale-benchmarks.mjs:65-96,198-203`), (4) default-on exit 2 | `[SHIPPED (PR #84)]` | CLI (`HeadlessRunner.cpp`, `StateHelpers.h`, `Arguments.cpp`) | Post-export verify, `--allow-invalid`, runners, and default-on exit 2 shipped |
| Recompute/assert `curOverlap`/`curOOB`/`curUnrouted` in LP commit using one `snapIOVal`/`snapCfg` snapshot | `[SHIPPED @2bcaed9]` | LP/SA (`CompactorSA.cpp`) | Broken/stale IO candidates rejected; zero hardcoded zeros |
| Unify 32-destination truncation in `RouterInternal.h` with explicit refusal matching `IncrementalRouter.cpp:535-556` | `[SHIPPED @2bcaed9]` | Router (`RouterInternal.h`) | Uniform refusal for `>32` dsts; `testPortLimit32UniformRefusal` green; `PortBitSet` deferred |
| Fix latent `epsilon <= 0` contradiction uniformly across `validateState`, `syncState`, and perturb paths (default `500`, unreachable via CLI/WASM) | `[SHIPPED @2bcaed9]` | SA (`CompactorSA.cpp`, `CompactorSAPerturb.cpp`) | `testEpsilonZeroConsistency` green |
| WASM ST `-sMAXIMUM_MEMORY` ceiling (512 MiB) + align `resolveThreadLimits` fallback (`4`) with `PTHREAD_POOL_SIZE` | `[SHIPPED @34a46ec]` | WASM (`engine/CMakeLists.txt`, `web/src/domain/stateTransforms.ts`) | ST/MT share 512 MiB cap; thread fallback aligned (WASM link verified in CI) |
| Engine/worker `exportLayoutJson` guard + one-command-at-a-time queue + WASM `seed` exposure | `[SHIPPED @34a46ec]` | WASM/Web (`WasmBindings.cpp`, `workerClient.ts`, `optimizer.worker.ts`, `types.ts`) | Export rejected while running; queue tested in `workerClient.test.ts` |
| Missing Phase 0 tests: `--strict`, `epsilon=0`, broken LP commit, 33/40-port refusal, ST seeded determinism ctest, `tests/web` covering `web/src/engine/*` | `[SHIPPED @1a92740]` | Tests (`RouterTests.cpp`, `test-cli-strict.mjs`, `workerClient.test.ts`) | All tests green locally; CI `test:cli` step deferred (`workflow` scope) |

### Phase 1 — Now: Honest Measurement, Replay & Falsification

| Item | Badge | Seam / Evidence | Gate / Kill |
|---|---|---|---|
| `--benchmark-json` (P50/P95, `validTrialRate`, seed list, host CPU/RAM) + distinct per-trial seeds | `[SHIPPED @72a82a3]` | Bench (`benchmark-utils.mjs`, `run-scale-benchmarks.mjs`, `run-benchmarks.mjs`) | Verified on `preset-cases.json` and `coupled-v75-case.json` |
| `check:data:graph` asserting exact committed census (§3) — no `167/217/60/41` tuple | `[SHIPPED @72a82a3]` | Data (`scripts/sync_game_data.py`, `package.json`) | Passing locally; CI `--check-graph` step deferred (`workflow` scope) |
| WASM binary size gate (`<4 MiB`) + small-case numeric ST/MT/native parity check (`cliArea <= wasmArea`) | `[PARTIAL @72a82a3]` | `run-benchmarks.mjs` (CI size step deferred) | `cliArea <= wasmArea` shipped; `.github/workflows/web-wasm.yml` size step pending `workflow` scope |
| `Δ == recompute` property test + replay baseline + objective/selection contract (`useSimplifiedWireLength` vs LP `calcValidEnergy` vs `(area, energy)`) | `[PARTIAL @1a92740]` | Energy/Tests (`RouterTests.cpp`: `testEnergyDeltaMatchesRecomputeReplay`) | Multi-step both-mode replay green; **no big-bang `EnergyModel` rewrite** |
| User-shaped blueprint fixtures (GUI starter presets), tight-bbox area, routed length, bends, buildability round-trip | `[SHIPPED @72a82a3]` | Bench (`tests/benchmarks/preset-cases.json`) | 3/3 valid on all 3 presets ([v100-spike-log.md](v100-spike-log.md)) |
| Tightly coupled `V≈75/100` falsification fixture (single component, shared hub/bus/water, tighter-than-initial area gate, independent seeds) + E2 phase timing | `[SHIPPED @cb3457c]` | Bench (`tests/benchmarks/coupled-v75-case.json`, `HeadlessRunner.cpp`) | **Falsified:** `0/3` ST, `1/3` MT-4 valid; dominant failure is `powerPenalty` + residual `unrouted` (see [v100-spike-log.md](v100-spike-log.md)) |
| In-engine `budgetMs`/`--budget-ms`, atomic best-valid checkpoint/resume, progress phase/percent | `[PARTIAL @cb3457c]` | Session/CLI/WASM (`StateHelpers.*`, `Arguments.*`, `WasmBindings.cpp`, `types.ts`) | `budgetMs`, `phase`/`progressPercent`, and checkpoint save/load test shipped (`testBudgetMsStopsPromptly`) |

### Phase 2 — Next: Targeted Router, Shrink & SA Experiments

| Item | Badge | Seam / Evidence | Gate / Kill |
|---|---|---|---|
| Stage-1c failed-net index (`failedNets_`) replacing full `0..netCount_` scan | `[SHIPPED @3db11f2]` | Router (`Router.h`, `IncrementalRouter.cpp`) | `1.92–2.05×` incremental speedup on `benchmark:router`; `failedNetCount()` invariant tested |
| Remove hardcoded `ConstrainedFirst` from Stage-3 fallback; preserve MT `topologyCacheValid`; move-based `syncFromRoutesMove` avoiding duplicate copies on accepted fallback rollback | `[PARTIAL @3db11f2, @1f6072c]` | Router/SA (`IncrementalRouter.cpp`, `CompactorSA.h`) | Stage-3 & move-restore shipped; `incRouter.reset()` kept on `copyFrom` for safety |
| Wire `enableAdaptiveExpansion` into `ScalingBenchmark`; add `RouterOptions` overload to `matchesConfig` | `[SHIPPED @3db11f2]` | Router/Bench (`Router.h`, `CompactorSAPerturb.cpp`, `ScalingBenchmark.cpp`) | Option reachable & measured (`-28.6%` overlap caps, `+4.8%` exp); stays opt-in |
| Wire `RouteCache::getHitRate()` into `ScalingBenchmark` before funding any cache ladder | `[SHIPPED @3db11f2]` | Router/Bench (`ScalingBenchmark.cpp`) | `hit_rate=0.0556` (`6/108`) on `wuling_53` → **cache-ladder work cut** |
| Seeded accepted-trajectory A/B: `portExitGuardMode` default promotion, exit-aware proposal generation, port-aligned warm start | `[PARTIAL @b55a89b]` | SA (`CompactorSA.h`, `CompactorSAPerturb.cpp`, `ConstraintGeometry.*`) | `portExitGuardMode` stays default `Off`; opt-in `--exit-aware-proposals` (`default false`) shipped (`v75` MT-4 `--auto-pylons` `1/3 → 3/3` valid, [v100-spike-log.md](v100-spike-log.md)); warm-start open |
| Cooling-budget sweep (`~17,030`-step `minTemperature` stopping rule vs `V`/MT) | `[PARTIAL @8e25b34]` | Bench ([v100-spike-log.md](v100-spike-log.md)) | `v75` ST sweep (`0.9990/0.99935/0.9996`): `0.99935` wins (`1/3` vs `0/3`); MT-4 + `--auto-pylons` hits `3/3` valid |
| Auto-shrink failure cooldown + unlock `routeAll` from `unique_lock(stateMutex_)` | `[SHIPPED @1f6072c]` | SA (`CompactorSA.h`, `CompactorSA.cpp`) | `v75` P50 wall-clock `-44%` ST (`13.1→7.3 s`), `-40%` MT-4 (`8.6→5.2 s`); cooldown unit-tested |
| COW/batched MT push; cluster `Rotate90` on shipped BFS mover; overlapping-window LNS (6–16 nodes) & ILS/reheat | `[PARTIAL @1f6072c]` | SA/MT (`CompactorSAPerturb.cpp`, `CompactorSA.h`) | Cluster `Rotate90` & MT `copyFrom` topology cache preservation shipped; 30% conflict-bias + `maxStagnationReheats=2` and overlapping-window LNS (6–12 nodes) tested & reverted ([v100-spike-log.md](v100-spike-log.md)) |
| LP route-reuse fast-path; axis-aware pylon pre-assignment; disable post-SA grid growth in `repairStarvation` | `[PARTIAL @8e25b34]` | LP/Pylons (`CompactorLP.cpp`, `CompactorLP1D.cpp`, `PylonManager.*`, `StateHelpers.cpp`) | Route-reuse, axis-aware pylon tie-break, and `allowGridExpand=false` shipped & tested; full incremental LP verdict open |

### Phase 3 — Later: Evidence-Gated Only

| Item | Badge | Gate |
|---|---|---|
| Pareto area-vs-routed-length exposure | `[SHIPPED @ed84b43]` | Bounded 16-pt frontier in `CompactorSA`, `StateHelpers`, CLI, WASM `getStateJson()`, `types.ts` ([v100-spike-log.md](v100-spike-log.md)) |
| Interval-sweep `compact1D` (drop `O(W·H)` grids at `CompactorLP1D.cpp:465-560`) | `[DEFERRED: E2 LP 0.2-3.3% < 10% gate]` | Finalize (LP upper bound) is `0.2%–3.3%` wall-clock on `v75`/`wuling_53` ([v100-spike-log.md](v100-spike-log.md)) |
| Offline OR-Tools oracle for pylon/IO/depot assignment (golden vectors only) | `[DEFERRED: E5 (ortools unavailable)]` | ≤60 s / ≤2 GB on 20-fac subproblem, ≥3% gain or rescue; never in `engine/`, CI-required, or WASM |
| Optional local/remote refine service behind `OptimizerBackend` | `[PARTIAL @b57110b]` | Client-side `RemoteRefineClient` shipped behind `OptimizerBackend` (`web/src/engine/remoteRefine.ts`, `tests/web/remoteRefine.test.ts`); server endpoint external/optional |

---

## 5. Explicit Cuts & Non-Goals

| Proposal | Badge | Reason |
|---|---|---|
| `FlowEvaluator` / `flowDeficiency` / `kappa` soft flow term | `[CUT: no capacity data]` | `data/facilities.json` has zero capacity/throughput/rate fields; revisit only with a data-model contract |
| Strict recipe-DAG partition, `ClusterMap` ≤6, `ACG` machinery | `[CUT: cyclic + unseparated graph]` | Graph stays cyclic even without dismantlers; real `wuling_53` components are `43` (SP-hub) / `13` (deg≥4) |
| H1/H2 multilevel coarsen/uncoarsen + macro rectangles | `[CUT: E4 unmet]` | Fights bbox objective and global pylon/IO/bus coupling; keep flat H0 + windows unless E4 passes |
| PathFinder / negotiated congestion R&R on every SA move | `[CUT: E3 contention low]` | Only consider as coarse/final repair (`StateHelpers.cpp:219`) if a real coupled fixture shows material cell congestion |
| UCB bandit / island / replica-exchange MT | `[CUT: premature]` | Unvalidated until cooling/shrink/guard experiments land |
| Big-bang `EnergyModel` rewrite | `[CUT: unproven outcome delta]` | Replaced by Phase 1 `Δ == recompute` property test + replay gate |
| Speculative `PortBitSet` for >32 ports | `[CUT: kill path chosen]` | Shipped max is 14 in / 7 out / 20 total; unify refusal instead |
| In-engine CP-SAT / BnB window solver | `[CUT: dependency/size]` | Violates zero-dependency core/WASM invariant |
| Shared physical trunks / Steiner trees | `[CUT: game semantics]` | Requires explicit splitter/converger facilities; 2-terminal nets dominate |
| "Make MT-SA opt-in" (former `future` §7.5) | `[SHIPPED]` | Already opt-in in both GUIs and CLI (`--threads 0`) |

---

## 6. Owner Decisions & Risk Register

**Ranked Owner Decisions:**
1. **Fund only Phase 0/1 now** — hold `V≈100` architecture spend until Phase 1 falsification evidence exists.
2. **Export contract sequence** — post-`buildExportLayout()` verify → `--allow-invalid` → update both runners → default-on `--strict` exit 2 (shipped in PR #84); mirror guard in browser export.
3. **Keep `wolong_coupled_v100` diagnostic (`required: false`)** — promote only after a player-derived tightly coupled fixture with independent seeds and tighter-than-initial gates exists.
4. **Docs governance** — keep this roadmap + [v100-spike-log.md](v100-spike-log.md) as the sole planning pair (legacy plans redirected; untracked `.agents/plan.md` tombstoned locally). Skip adding a CI freshness script unless drift recurs.
5. **WASM safety before scaling** — ST `-sMAXIMUM_MEMORY`, worker queue/export guard, WASM `seed`; `budgetMs`/checkpoint/resume in Phase 1.
6. **De-big-bang energy work** — property test + objective/selection contract + replay baseline before any semantic change.
7. **Keep flow/`kappa` cut** until capacity/throughput data exists.

**Key Risks:**
- **Invalid exports:** default CLI now refuses invalid exports with exit 2 (`--allow-invalid` opts out); browser export guards active runs. Mitigated by Phase 0 + PR #84.
- **Latent >32 mismatch:** `RouterInternal.h` truncates while `IncrementalRouter` refuses. Mitigated by Phase 0 unification.
- **Benchmark fool's gold:** weak `v100`, repeated seeds, loose `maxArea`, rollback-only E3, and external process timeouts can mask real regressions. Mitigated by Phase 1.
- **Unbounded ST WASM memory & unseeded web bugs:** ST lacks `-sMAXIMUM_MEMORY` and `randomSeed` is always `-1` in browser runs. Mitigated by Phase 0.
- **MT sync overhead / silent clamping:** `ThreadState::copyFrom` resets `incRouter` unconditionally; `CompactorMT.cpp:30-32` silently clamps threads to `hardware_concurrency()`.

---

## 7. Code Anchors & Public References

- **SA / LP / Pylons:** `engine/src/optimizer/{CompactorSA.h,CompactorSA.cpp,CompactorSAPerturb.cpp,CompactorSAMetrics.cpp,CompactorMT.cpp,CompactorLP.cpp,CompactorLP1D.cpp,PylonManager.cpp,ConstraintGeometry.cpp,WolongGeometry.cpp,StateHelpers.h,StateHelpers.cpp}`
- **Router:** `engine/src/optimizer/{Router.h,Router.cpp,RouterInternal.h,RouterVerify.cpp,IncrementalRouter.cpp}`
- **CLI / WASM / Web:** `engine/src/cli/{Arguments.h,Arguments.cpp,HeadlessRunner.cpp}`, `engine/src/wasm/WasmBindings.cpp`, `web/src/engine/{backend.ts,optimizer.worker.ts,protocol.ts,workerClient.ts}`
- **Benchmarks / Data / CI:** `tests/benchmarks/{scale-cases.json,scale-cases-v100.json,cases.json,ScalingBenchmark.cpp,run-scale-benchmarks.mjs,run-benchmarks.mjs,benchmark-utils.mjs}`, `scripts/sync_game_data.py`, `data/{facilities,items,recipes}.json`, `.github/workflows/web-wasm.yml`
- **Background literature:** PathFinder (McMurchie & Ebeling, FPGA 1995), Hadlock (Networks 1977), LNS/ALNS (Pisinger & Ropke; Mara et al. 2022), ILS (Lourenço et al.), Wolsey (*Integer Programming* — difference constraints), OR-Tools CP-SAT (offline oracle only).
