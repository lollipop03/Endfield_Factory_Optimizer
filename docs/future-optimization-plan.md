# Endfield Factory Optimizer — Future Optimization Development Plan

**Baseline:** `main` @ `2622b31` (v1.5.0). **Date:** 2026-12-24.
**Method:** 11 read-only specialist `pi` workers orchestrated through `hc` (herdr-core), each auditing a distinct seam against real source, followed by a bounded adversarial council chair (`pi-critic`) that re-verified 25 load-bearing claims in code: **20 CONFIRMED, 2 OVERSTATED, 3 WRONG**.
**Evidence:** 12 audit reports (11 seams + council chair, ~204 KB) live outside this repository at `~/.gemini/antigravity/brain/87c06853-9bf4-4f46-9e99-8c2d392962b6/scratch/reports/`, with the source-of-intent conversation at `…/scratch/chatgpt_source.md`. Every claim below carries a `file:line` so it can be re-verified against the tree without them.

---

## 1. Executive Summary

The ChatGPT review that started this thread was written against an **older ZIP**. Measured against `HEAD`, the engine already ships the reusable A* workspace, multi-source/target port search, constrained-first ordering, dependency-aware incremental routing, dual-layer belt/pipe occupancy, LP compaction, pylon management, pinning and MT-SA. **The frontier is therefore not "add the ideas in the review" — it is (a) close the correctness holes the review could not see, (b) make the system measurable, and (c) only then add cluster/flow machinery for `V≈100`.**

Five findings dominate everything else:

| # | Finding | Evidence | Impact |
|---|---|---|---|
| 1 | **Invalid layouts can be emitted, with exit code 0.** The blueprint is saved, `Status: FAIL` printed, then `return 0`. | `HeadlessRunner.cpp:149-176` | Users and CI can consume power/IO-infeasible layouts. Blocks every "trust the output" gate. |
| 2 | **`epsilon = 0` silently forces `isValid() == false`,** and the LP power/IO pre-check is conditioned on `best.valid &&`, so a valid state can be committed with penalties recomputed as zero. | `CompactorSAMetrics.cpp:374-392`, `CompactorSA.cpp:656-663`, `CompactorLP.cpp:105-106` | Silent state corruption + 28/30 LP rollback rates. |
| 3 | **32-port cliffs in routing are silent.** Port index ≥ 32 skips item-consistency and one-to-one reservation; destination goals are truncated to 32. | `IncrementalRouter.cpp:432,447`; `RouterInternal.h:328,507`; `Router.h:239` | Item-mix corruption and false "unroutable" verdicts — exactly the candidate-cap failure class the review hypothesised, in a place it did not look. |
| 4 | **Nothing measures the target.** Largest gated case is 53 nodes/55 nets; largest WASM case 22. No seed, no JSON output, no `V=75+` fixture, and validation gates allow 4–6× footprint slack. | `scale-cases.json`, `cases.json`, `benchmark-utils.mjs` | Every `V=100` proposal below is currently unfalsifiable. Fix this first. |
| 5 | **The data breaks the assumption the plan rests on.** The item graph is not a DAG (one 119-item SCC, plus a 218-recipe loop through bottle/jar families); the transitive closure of a target item is 253–317 recipes (median 282); `check:data` asserts no graph invariants at all. | `GameData.h:380,398`, `data/*.json` census in `pi-partition`/`pi-data-model` | "Partition the recipe DAG" is not implementable as stated; partitioning must run on the **net/plan graph with hubs excluded**, not on items. |

Two hard machine facts shaped the plan: this host has **2 cores / 952 MB** (11 concurrent agents OOM-kill; the fleet ran in waves of 4), and MT-SA's proposes are tuned for more threads than exist here. Plan accordingly.

---

## 2. Delta Audit — Shipped vs Open

| ChatGPT / user item | Status at `HEAD` | Evidence |
|---|---|---|
| Reusable A* workspace | **Shipped** | `RouterWorkspace` (`visitGen`, Dial `fBuckets`, `goalStamp/goalMask`) `Router.h` |
| Multi-source / multi-target search | **Shipped and default** | `PortSearchMode::MultiSourceTarget`, `RouterInternal.h` |
| Constrained-first net ordering | **Shipped** | `NetOrderingMode::ConstrainedFirst` / `AdaptiveFailFirst` |
| Dependency-based incremental routing | **Shipped (single net)** | `IncrementalRoutingState` — but **ignores `NetOrderingMode`** and is untested for `changedCount ≥ 3` |
| Top-K + Top-P hybrid candidate search | **Open** | pairwise modes exist; softmax K/P policy does not |
| Fail-adaptive port expansion | **Partial** | `PairwiseAdaptiveExpand` + `onlineSuccessExpEwma_`/`allowOnlineAStarCap` |
| Rip-up & reroute / negotiated congestion | **Open** | no history-cost or congestion term anywhere |
| Dual-layer belt/pipe occupancy | **Shipped** | `CellState`, `RouterVerify.cpp` |
| LP compaction (1D difference constraints) | **Shipped** | `CompactorLP*`, `CompactorLP1D.cpp` |
| Recipe-DAG clustering / multilevel | **Open** (and premise is wrong, see §1.5) | no `ClusterMap`, `coarsen`, `partition` symbols |
| Cluster-aware / LNS moves | **Open** (one precedent) | `tryWolongBusClusterMove` is the proven skeleton |
| Marked/structured pylon coverage | **Shipped, single-anchor** | `CompactorLP1D.cpp:655-672` freezes one pylon per solve |
| Converger / Splitter flow topology | **Open (by design)** | `CellState` decoupled on purpose; `isValid()` has **no** flow term |
| MT-SA | **Shipped** | `CompactorMT.cpp` — with a starvation bug, §4 Phase 2 |
| Benchmarking at `V=100+` | **Open** | see §1.4 |

---

## 3. Target Architecture (post-plan)

```
                    ┌──────────────────────────────────────────────┐
  data/*.json ────► │ GameData + RecipeGraph (plan graph, hub-aware)│
                    └──────────────┬───────────────────────────────┘
                                   ▼
        ┌──────────────── ClusterMap (deterministic, no RNG) ───────────────┐
        │  derived, never serialized · ≤6 members · ACG-refined for globals │
        └───────┬───────────────────────┬───────────────────────┬──────────┘
                ▼                       ▼                       ▼
      Cluster rigid/rotate moves   Regional LP domain      Exact ≤5 solver
      (SA hot loop, incremental)   (frozen halo)          (window, bounded)
                └───────────────┬───────┴───────────────┬───────┘
                                ▼                       ▼
                    One EnergyModel (7 terms, exact)  RouterTelemetry POD
                                ▼
                  Router: cache ladder + reuse hint + bounded R&R (late-SA only)
                                ▼
              Read-only FlowEvaluator (deficiency) ──► kappa term (flagged, post-gate)
                                ▼
         CLI --strict/--seed/--benchmark-json ──► WASM parity harness ──► web
```

**Invariants that survive every phase:** zero-dependency C++17 in `engine/`; the same code compiles to native and WASM(+pthreads); integer-exact energy; `layout.json` backward compatible; `CellState` never gains a flow field; deterministic output under `--seed` for ST (area + route set), counters/ranges only for MT.

---

## 4. Phased Plan

Each phase ships as small committed PRs on its own branch type, and each has a **kill criterion** — the experiment that says "stop, do not fund the next phase".

### Phase 0 — Stop shipping wrong artifacts (correctness only, no algorithms)

| Item | Files / symbols | Gate |
|---|---|---|
| LP commit path: recompute penalties instead of `best.valid &&` short-circuit | `CompactorLP.cpp:105-106`, `CompactorSA.cpp:622-625` | deliberately broken layouts rejected 100% |
| `--strict` feasibility gate + nonzero exit before save | `HeadlessRunner.cpp:149-176`, `cli/Arguments.*` | unpowered / split-bus / double-conduit layouts fail the run |
| `epsilon == 0` semantics | `CompactorSAMetrics.cpp:374-392` | `epsilon=0` no longer forces `isValid()==false` |
| Port de-cliff to `PortBitSet` | `IncrementalRouter.cpp:432,447`, `RouterInternal.h:328,507` | 40-port synthetic node routes with correct item + one-to-one reservation |
| Un-guarded per-pass verdicts in LP | `CompactorLP.cpp:274-295` | 0 area/energy change on all 5 scale cases |

PR boundaries: `fix(lp): commit path`, `feat(constraints): strict gate`, `fix(router): port bitset` — never bundled with a stochastic change.
**Kill:** if the 40-port fixture needs new `GameData` fields, cap `kMaxPorts=32`, assert it in `check:data`, document the limit and move on.

### Phase 1 — Make everything measurable (and run the falsification test)

| Item | Files / symbols | Gate |
|---|---|---|
| `--seed` + deterministic PRNG plumbing (honest scope: ST bit-identical, MT counters only) | `cli/Arguments.*`, `CompactorSA.*`, `benchmark-*.mjs` | 2 seeded ST runs → identical area + route set |
| `--benchmark-json` with per-trial P50/P95 + `validTrialRate` | `tests/benchmarks/*`, `RouterBenchmark.cpp` | parses for all 5 cases; zero stdout scraping |
| `RouterTelemetry` POD (opt-in, zero-cost off) + `FailKind` histogram | `RouterWorkspace`, `IncrementalRouter.cpp` | disabled-mode wall time within 1% of `HEAD` |
| Wire the existing `maxMedianTimeMsByMode` as a **response-time gate** (`required:false` for 2 weeks, then promote) | `scale-cases.json` (present in all 5), runner | P95 ≤ 40 s at V≤53 |
| **Falsification run:** author ONE `V=75` case and run it through the *unmodified* engine | `scale-cases.json`, generator seed | run ends with a named failure mode (`FailKind` histogram or "valid but slow") |
| Data truth: `check:data:graph` + committed graph stats | `scripts/`, `data/classes.json` | generator reproduces committed census byte-identically |

**Kill:** if the unmodified engine already returns a valid `V=75` layout inside budget, delete the whole `V=100` cluster of proposals and spend the budget on quality at `V≤50`.
**Kill (partition):** if hub-removed components at `V=53` stay at 9–13 nodes, clusters exceed κ=6 and cluster moves degenerate — stop before Phase 3.

### Phase 2 — Value at the current target (`V<15`, plus `V=53` which CI already runs)

| Item | Owner seam | Expected effect | Gate |
|---|---|---|---|
| Iteration-coupled, memoized, failure-cooldown shrink hook (one hook, not three) | energy + perf | deletes an unbounded stream of full re-routes under the write lock | MT-4 mean area ≤1.1× ST on all 5 cases (closes the 187.4 → ~84 gap) |
| Incremental LP verdict: replace `routeAll` in `evaluateAndAccept` + per-pass validation | lp-compact | −50% router calls per `compact()` at V=53 | 0 area/energy regressions |
| Pylon pre-assignment before the LP (disjunction instead of single frozen anchor) | exact-geo + constraints | removes dominant rollback cause | `lpReverted` ↓, area not worse |
| One `EnergyModel` + `Δ == recompute` property test + `validateBreakdown` | energy | kills the three-definitions drift | byte-identical energy vs `2622b31` on 10 `cases.json` layouts |
| COW/batched MT push path (no full materialized state inside the lock) | perf | 1.5–3× MT-SA throughput at V=50 | 4-thread speedup ≥2.0× |
| Interval-sweep `compact1D` (drop the O(W·H) term) | lp-compact | unlocks V=100+ compaction | compaction ≤250 ms/call at V=100 |

**Kill:** if memoization does not move MT area, the ST/MT gap is routing variance, not shrink cadence — delete three seams' shrink proposals.

### Phase 3 — One cluster, one mover

| Item | Owner seam | Gate |
|---|---|---|
| `RecipeGraph` plan-graph builder (hub-aware, fan-out aware) | partition | reproduces 167 items / 217 edges / 60 bridges / 41 articulations |
| `ClusterMap` + deterministic `Partitioner` (no RNG at all → gateable before `--seed`) | partition | cut ≤35%, clusters ≤⌈V/4⌉, identical map in 100 runs |
| `tryClusterRigidTranslate` / `Rotate90` + incremental `tryClusterMove` (replaces O(n) overlap recompute) | sa-scale | `benchmark:scale` energy −10% at equal wall clock |
| Atomic Constraint Groups (ACG) refinement + per-ACG penalties | constraints | cluster moves cannot leave `curPowerPenalty > 0` in a touched group |
| Disable grid expansion during post-SA repair | constraints | grid never grows post-SA |

**Kill:** if hub-removed components stay large, the mover degenerates → stop, keep only ACG + partition (both are useful alone).

### Phase 4 — Router and flow policy, gated on Phase 1 data

| Item | Owner seam | Gate |
|---|---|---|
| Per-net port-pair reuse hint + cache ladder | router | cache hit ≥0.60 on dense synthetic (from ≈0.05); A* expansions −25% |
| `NetOrderingPlan` shared by `routeAll` and `IncrementalRoutingState` | router | unrouted count non-increasing on 50 randomized dense layouts |
| Bounded negotiated R&R, restricted to late-SA / LNS / finalization | router | V=50: 0/102 unrouted in ≤2 rounds, wall +≤15% |
| Read-only `FlowEvaluator` + `flowDeficiency` (Phases 0–1 only) | flow | edge set == `{i : routes[i].success}`; deficiency integer-exact |
| `kappa` soft flow term behind a flag | flow | `kappa=0` reproduces `HEAD` energy byte-for-byte |
| LNS destroy-and-repair with per-net failure counters | sa-scale | best energy −8% on `wolong_aic_wuling_53`, no TSAN race |

**Never bundle:** LP commit fix with anything stochastic; port-bit width with cluster moves; flow evaluation with any energy term.

---

## 5. Deferred / Cut (do not fund yet)

| Proposal | Why not now |
|---|---|
| Native CP-SAT / BnB window solver for k≤5 | 576⁵ before pruning; boundary dominance unsound across external nets. Keep an **offline** OR-Tools oracle emitting golden vectors only — never in `engine/`, CI's required path, or the WASM artifact. |
| Multilevel coarsen/uncoarsen | streams knowingly-invalid states into the GUI, zero V=120 coverage. |
| Dynamic re-partitioning during search | ungateable under current determinism. |
| Pareto archive / ε-constraint objectives | absent from every user ask; revisit after Phase 2 shows the single-objective ceiling. |
| Flow Phases 2–4, converger/splitter cost terms | depends on pipe capacity data that does not exist yet; ship `FlowEvaluator` read-only first. |

---

## 6. Risk Register

| Risk | Where | Mitigation |
|---|---|---|
| Non-determinism masquerading as improvement | all stochastic seams | Phase 1 `--seed` + declared equality scope; partitioning is RNG-free by construction |
| Invalid layout escaping to users/CI | `HeadlessRunner` | Phase 0 `--strict` gate; assert in `verifyRouting` + `check:data` |
| Cluster moves invalidating routing state | `IncrementalRoutingState` | mover must invalidate every member's `nodeIdxToNets` before `evaluateMove(changedCount=k)`; R&R never in the T-high loop |
| Global constraints silently regionalised (pylon/IO/depot bus/water) | constraints | clusters refined to ACG unions; grid expansion off during uncoarsen |
| WASM divergence (memory, threads, binary size) | `WasmBindings.cpp`, `web/` | parity harness (ST/MT/native) + pose-delta frames; `GUI_MAX_GRID_SIZE` raised with the V=100 case |
| 2-core / 1 GB host | MT-SA tuning | MT-SA opt-in below 4 cores; the fleet itself is a demonstration of the response-time budget |
| Item-graph premise wrong | partition | partition the net/plan graph with hubs excluded; never item-level components |

---

## 7. Owner Decisions Needed (recommended defaults in bold)

1. **Response-time contract:** **P95 ≤ 40 s at V≤53**, gate `required:false` for two weeks then promote.
2. **Is V=100 funded now?** **No** — Phase 1's V=75 falsification run decides.
3. **Determinism contract:** **ST bit-identical on (area, route set); MT on counters/ranges only**, named in the gates so nobody "fixes" MT into a flaky equality.
4. **Third-party boundary:** **offline OR-Tools oracle for golden fixtures allowed; nothing in `engine/`, CI required path, or WASM.**
5. **MT-SA default on ≤4 cores:** **opt-in** until Phase 1 parity lands.

---

## 8. Study / Prototyping Track (mapped to phases)

| Phase | Read / prototype |
|---|---|
| 0 | Nothing new — the fixes are code-reading exercises (`CompactorLP`, `HeadlessRunner`, `IncrementalRouter`) |
| 1 | Measurement discipline: P50/P95 vs mean, seeded reproducibility, hash-stable fixtures (`pi-platform-bench`); `Essentials of Metaheuristics` ch. on tuning |
| 2 | Incremental verification & compaction: Wolsey *Integer Programming* (difference constraints), LP warm-start literature |
| 3 | FLP + VLSI: block vs detailed layout, METIS/KaHIP coarsening ideas — **read, do not import**; `Ahuja/Manganti/Orlin` for cut/flow objectives |
| 4 | Matheuristics: LNS + exact repair, PathFinder negotiated congestion, `MIT 15.053`/`15.093J` for problem framing; OR-Tools CP-SAT offline for oracles |

---

## 9. Audit Trail

| Worker | Seam | Report |
|---|---|---|
| `pi-router` | A*, port policy, incremental routing, R&R | `reports/pi-router.md` |
| `pi-sa-scale` | SA/MT-SA kernels, cluster moves, LNS | `reports/pi-sa-scale.md` |
| `pi-exact-geo` | exact local solvers, Pareto macros, LP coupling | `reports/pi-exact-geo.md` |
| `pi-platform-bench` | benchmarks, telemetry, differential tests, WASM/web | `reports/pi-platform-bench.md` |
| `pi-partition` | plan graph, clustering, multilevel | `reports/pi-partition.md` |
| `pi-lp-compact` | CompactorLP, compaction scaling | `reports/pi-lp-compact.md` |
| `pi-constraints` | pylon/IO/depot/water/pinning feasibility | `reports/pi-constraints.md` |
| `pi-flow` | belt/pipe flow, converger/splitter, ratios | `reports/pi-flow.md` |
| `pi-data-model` | game-data census, difficulty classes, gates | `reports/pi-data-model.md` |
| `pi-energy` | energy definition, exactness, shrink, objectives | `reports/pi-energy.md` |
| `pi-perf-arch` | hot loops, memory, parallel scaling | `reports/pi-perf-arch.md` |
| `pi-critic` | adversarial council chair, claim verification | `reports/pi-critic.md` |

Reports are not committed (they reference absolute paths); re-run any seam by reading the same files at `HEAD`. Council note: no `council-*` agent profiles exist on this host, so `pi-critic` ran **council mode in degraded shape** — three sequential `oracle` advisors (correctness / cost-ROI / product-platform stances), read-only, then a parent-written memo. Refuted during cross-exam: `pi-sa-scale` P1-1 (shrink unblocking), `pi-partition`'s "32 non-trivial SCCs" (actual: 7), `pi-data-model`'s "median V=4 / max 26" closure framing (direction right, numbers not derivable), plus one advisor claim about missing time gates (`maxMedianTimeMsByMode` is present in all 5 scale cases).
