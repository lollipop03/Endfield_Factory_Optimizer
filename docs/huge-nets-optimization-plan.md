# Huge-Net Optimization Plan (V ≈ 100)

Status: planning + spike (no runtime behavior change).
Scope: scale from the current ≤53-facility benchmark ceiling to **80–120 facilities, 100–200 nets**
(coupled recipe factories, Valley IV and Wolong/Wuling), under a hybrid runtime budget:
interactive browser WASM stays in the seconds range; native CLI may spend minutes on deep refinement.

This plan consolidates the future ideas discussed in the shared ChatGPT thread
(Top-K/Top-P candidate expansion, recipe-cluster decomposition with local solvers, multilevel/VLSI
and FLP directions) with a code-grounded spike and review of the current engine.

---

## 1. Executive summary

- **The raw count is not the cliff; coupling and density are.** A count-only spike with a
  106-facility / 110-net recipe-verified layout already finishes valid in ~5.4 s ST / ~1.8 s MT-4
  (§2.1). The real risk is a tightly coupled single-component factory with shared hubs, pylons,
  IO/bus/water/conduit constraints and tight bounding-box packing.
- **Order of work:** measure first → harden the existing search/routing engine → add overlapping
  window/cluster search and ILS → add bounded multi-net repair/negotiation at coarse cadence →
  add multilevel hierarchy only if measurement justifies it.
- **Highest-ROI first moves** (low risk, grounded in code):
  1. V≈100 benchmark suite, failure taxonomy and router/search telemetry (E0 done, E1–E4 next).
  2. Search-layer leap: adaptive move portfolio, generalized rigid cluster moves, overlapping-window
     LNS, reheating/ILS/memetic loop, island/replica MT, normalized temperature/penalties.
  3. Incremental-router hardening: failed-net spatial index instead of all-net Stage-1c scans,
     no `incRouter.reset()` when topology/grid is unchanged, bounded Stage-3 full fallback,
     port ≥32 parity, cheaper undo/state copies.
  4. Net ordering + joint port assignment first; bounded targeted rip-up/reroute and
     PathFinder-style negotiation only as coarse/final repair if failure data shows cell congestion
     is material.
  5. Top-K/Top-P/Kmax/τ as an **adaptive search-effort and candidate-ordering controller**
     (cap escalation, pairwise/batching, move/operator scheduling), not as a default replacement for
     the exact multi-port `MultiSourceTarget` search.
- **What not to do first:** strict recipe-DAG macro partitioning into independent rectangles,
  per-SA-move negotiated congestion, CP-SAT inside WASM/core, shared physical trunks across nets,
  or penalizing crossings without updating the energy objective. Reasons in §7.

---

## 2. Evidence base

### 2.1 E0 spike result (measured on this branch)

Fixture: two copies of `wolong_aic_wuling_53` stacked vertically (copy 2: `id+100`, `y+50`,
`ioLines.maxBusPorts=2`, `maxBusSections=24`), grid 55×96, 106 nodes / 110 nets, recipe-integrity
validation (`validateCaseRecipeIntegrity`) passes. Command parameters match the scale suite:
`--iterations 22000 --temp 70 --cooling 0.99935 --auto-shrink --enable-lp --enable-dynamic-ports`.

| Fixture | V / nets | effective iters | ST median | MT-4 median | valid | routed | area | peak RSS |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| `wolong_aic_wuling_53` (single trial) | 53 / 55 | 17,159 / 17,500 | 2.31 s | 0.81 s | 1/1 | 55/55 | 2,150–2,322 | 8.8–11.1 MB |
| merged 2× (E0, 3 trials) | 106 / 110 | 17,159–17,500 | 5.38 s (4.55–5.45) | 1.75 s (1.67–1.91) | 3/3 | 110/110 | 4,650–5,022 | 11–18 MB |

Reproduce E0: clone `wolong_aic_wuling_53` (copy 2: `id+100`, `y+50`,
`ioLines.maxBusPorts=2`, `maxBusSections=24`), write to JSON, validate with
`validateCaseRecipeIntegrity`, then run:

```bash
./build/headless/Endfield_Factory_Optimizer --headless \
  --input <merged.json> --output <out.json> \
  --width 55 --height 96 --iterations 22000 --temp 70 --cooling 0.99935 \
  --auto-shrink --enable-lp --enable-dynamic-ports \
  --threads 0   # replace with 4 for MT-4
```

Interpretation and caveats:
- Effective iterations stop when `minTemperature` is reached, before `maxIterations`; with default
  cooling this is ~17k steps → only ~170 moves/facility at V=100.
- Doubling size with two spatially disconnected halves costs ~2.3× ST / ~2.2× MT-4: near-linear
  count scaling. **A coupled single-component 100-facility layout is still untested and is an E1
  priority.**
- The A* state space (grid size) dominates: disabling LP gains ~8% (4.99 s, same area), while
  disabling auto-shrink slows the run to 8.50 s (+56%) and leaves area at 5,280. Routing cost and
  grid extent matter more than LP overhead.

### 2.1b E1 coupled fixture + telemetry (done)

- Added a recipe-validated single-component V≈100 fixture
  (`tests/benchmarks/scale-cases-v100.json`, `wolong_coupled_v100`: 106 nodes / 110 nets,
  two stacked `wolong_aic_wuling_53` modules linked by two cross-module conveyor nets; generated
  by `tests/benchmarks/generate-v100-cases.mjs`; active net graph connected).
- Added `--seed` (CLI + scale runner pass-through) and `RoutedNet::failReason`
  (`PortsInvalid`, `ExitsBlocked`, `ExitsBlockedByPlacement`, `MidGridBlocked`,
  `CappedByBudget`, `Unknown`).
- Added `endfield_scale_bench` (`tests/benchmarks/ScalingBenchmark.cpp`) for E1 telemetry.
  On `wolong_coupled_v100` (55×96, 500 random moves, seed 12345): full `routeAll` 1.29 ms,
  110/110 routed, 12,773 A* expansions; incremental 108 ms, ~4,623 moves/s, avg 5.38 affected
  nets/110, 8 full-fallback steps, avg 2,515 expansions/move. Failure snapshots on non-overlap
  moves: `ExitsBlocked=2258`, `MidGridBlocked=236`; on overlap moves: `ExitsBlocked=520`,
  `MidGridBlocked=51`, `CappedByBudget=21`.
- CLI diagnostic case passes (`ST 17.5 s / MT-4 3.9 s` single seeded run; valid, area 5,022 / 4,836;
  existing required scale cases also pass).
- Implemented early P1 slice: failure-reason telemetry, deterministic seeds (ST and MT base),
  temperature-adaptive local MOVE radius, connected-cluster rigid moves, opt-in adaptive
  expansion escalation (Phase 1→2 on capped A* failures), GUI grid cap 100.

### 2.1c E3 port-contention spike (done; ordering/avoidance rejected as default)

- Split `ExitsBlocked` into route-occupied exits vs `ExitsBlockedByPlacement` (neighbor building or
  out-of-bounds exit), and extended `endfield_scale_bench` with newly-failed histograms,
  rollback-only sampling (`commitEvery=0`), ordering modes, and the opt-in incremental scarcity
  policy. On rollback-only 1000-move sampling (median 3 seeds): coupled106 new failures are
  `ExitsBlockedByPlacement=162`, `ExitsBlocked=36`, `MidGridBlocked=39`, `CappedByBudget=14`;
  Wuling-53 is `171 / 31 / 47 / 9`. **Placement-blocked exits dominate (~60%), not route
  contention (~10–13%)**; previous full-snapshot counts were inflated by committed failed nets.
- Rejected as defaults: `ConstrainedFirst`/full-routeAll scarcity ordering lose initial routes
  (108/110 and 54/55 on coupled106/Wuling-53) and raise unrouted sums; soft A* exit-cell penalty
  increases expansions ~12–100% with no meaningful failure reduction. Existing E1 doc conclusion
  was revised to **target placement-aware move generation/exit occupancy first**, not negotiation.
- Kept opt-in `RouterOptions::incrementalPortScarcity` (default off): affected-net ordering by
  fewest open exits preserves full-routeAll counts while reducing new `MidGridBlocked` failures
  (39→26 coupled, 47→38 Wuling-53) and unrouted sum (~6%/3%) with similar wall time. Remaining
  P1/P2 work: placement exit-occupancy guard in move generation, Stage-1c spatial index,
  joint port assignment, ILS/reheat outer loop, H1/H2 hierarchy (gated by E4), negotiated/targeted
  rip-up-reroute (gated by E5).

### 2.1d Placement exit guard + router hardening (council-reviewed)

- Implemented opt-in `SAConfig::portExitGuardMode` (`Off|Reject|Retry`, default `Off`) with
  `--port-exit-guard off|reject|retry`, and a pure `OptimizerGeometry::placementExitGuardRejects`
  helper. Predicate matches `routeSingleNet` exit rules (building-free in-bounds exit per layer,
  port/item/depot locks, exterior-pump bounds, direct-attachment exemption, conduit skip) and
  rejects only newly-all-blocked endpoints after placement-clean candidates; no new energy term.
- Guard A/B on rollback-only 1000 moves (median 3 seeds): coupled106 `guard_rejected=69`,
  unrouted sum `259→167` (-35.5%) and non-overlap placement-blocked new failures `91→9`;
  Wuling-53 `guard_rejected=87`, unrouted sum `258→157` (-39.1%), placement failures `103→7`. Harness moves/s drop ~6–17%
  from guard overhead; CLI A/B also shows overhead, so default remains `Off` pending broader
  seeded scale gates. Retry mode is ST seeded-deterministic (verified identical output hashes).
- #2 after guard: `incrementalPortScarcity` with guard on preserves full-routeAll parity but its
  failure/unrouted gains clear the gate on coupled106 only (unrouted `167→155`, MidGrid `36→25`)
  and fail on Wuling-53 (unrouted `157→152`, ~3%), so it stays opt-in `false`; joint port
  assignment remains deferred until a prototype meets the E3 gate.
- #3 incremental-router hardening: Stage-3 full-fallback backup is built only when fallback is
  accepted, moved instead of deep-copied, and telemetry counters `totalFullFallbackAttempts` /
  `totalFullFallbackRejections` were added. E3 harness shows 58/58 rejected fallback attempts per
  1000 moves on coupled106 and 45/50 on Wuling-53, eliminating those route-vector copies.

### 2.2 Topology reality (data + presets)

- `data/recipes.json`: 320 recipes, 50 facilities, 210 items; only 19/50 facilities have recipes.
  Inputs per recipe mostly 1–2, outputs 1–2 (mean 1.45 in / 1.25 out).
- **The recipe graph is not a DAG:** one giant SCC of 218 dismantler/recycling recipes, plus 8
  two-recipe loops (4 PLANTER↔SEEDCOLLECTOR, 4 FURNACE↔GRINDER). Condensation edge-depth is 10 tiers.
  Plan dependencies via SCC condensation and exclude dismantler recycling when extracting clusters.
- Real-recipe endgame presets are **one active connected component** (41–43 active nodes,
  9–12 articulation points, 9–11 bridges, a 28–42-node biconnected core). Synthetic scale cases
  (`valley_megafactory_50` etc.) are clean disconnected lines (`[9,9,7,7,7]`) and are easier to
  cluster than real factories.
- Shared items create multi-sink nets: e.g. `ITEM_PROC_BATTERY_3` (5 sources / 7 sinks),
  `ITEM_LIQUID_WATER` (5/9), `ITEM_PLANT_MOSS_3` (4/4). Real-recipe layouts average ~1.0–1.05
  nets/node (synthetic cases 0.72–0.75).
- Target fixture shapes/grids suggested by the data (~46–48 cells/facility currently):
  - Valley mega-AIC: ~100 nodes / ~100–115 nets, ~75–85 × 65–72 grid (area ~4,600–5,500).
  - Wolong dual-layer fluid complex: ~100 nodes / ~115–130 nets, ~84×72.
  - Decoupled multi-line stress: ~96–100 nodes / ~90–110 nets.
  - **Note:** web GUI grid cap is currently 50 (`Defaults::GUI_MAX_GRID_SIZE`,
    `engine/src/optimizer/StateHelpers.h`), so V≈100 needs either a raised cap or CLI-only mode.

### 2.3 Current code facts that shape the design

- `Router::routeAll` is greedy sequential; default `PortSearchMode::MultiSourceTarget` enumerates
  **all** valid ports and solves them in one A* (all source exits seeded, all valid destination exits
  as goals). Destination exits are capped at 32 in the pattern/multi-goal bitmask path. Pairwise modes
  exist (`PairwiseBounded`, `PairwiseAdaptiveExpand`).
- `IncrementalRoutingState` maintains per-cell owners, an affected-net closure, an all-failed-net
  Stage-1c scan, EWMA expansion caps 64–384, and falls back to full `Router::routeAll` in Stage 3.
  `ThreadState::copyFrom` resets `incRouter` on MT sync.
- `RouteCache` is keyed on absolute poses and rarely hits on the SA hot path; `PortPairCache` is a
  wirelength heuristic cache, not a route cache. Port arrays/bitmasks in incremental routing only
  support ports < 32.
- Energy (`CompactorSA.h`) uses simplified Manhattan wire length by default and does **not** include
  routed length or intersections; crossings are legal and not penalized. Bends are soft-weighted.
- SA: fixed cooling `r=0.9995`, T=5→0.001 ≈ 17k steps; uniform global MOVE sampling over the grid;
  fixed operator mix (1/3 move/rotate/swap plus 15% Depot, 6% Wolong bus); only the Wolong bus has a
  rigid cluster move. MT shares one global temperature and elitist adoption.
- Constraints: all penalties are soft, but `isValid()` requires zero overlap, OOB, unrouted, power
  and IO penalties. Pylon reach is ~5 cells per side (interaction diameter ~12+); Valley
  loaders/unloaders attach to global North/West lines; Wolong uses bus caps, water sides, conduits
  (≤300 cells), dynamic Depot IO rewiring. These are global couplings, not macro-local.
- Web/WASM: browser threads require `crossOriginIsolated` + SharedArrayBuffer (otherwise silent ST
  fallback); frame JSON serialization runs at ~25 Hz; export metadata copies full routing; there is
  no budget/seed/checkpoint/resume API yet.

---

## 3. Guardrails

1. Keep the exact integer energy model, `LayoutState::isValid()`, `bestValidState` tracking, final
   `Router::verifyRouting`, `commitRoutedPorts` and backward-compatible JSON authoritative.
   Coarse/surrogate/negotiated proposals must always resolve through the exact oracle before
   acceptance/export.
2. New policies must be deterministic per seed (including MT scheduling) and thread-safe; keep RNG,
   caches and workspaces per worker.
3. Preserve hard game semantics: dual independent belt/pipe layers, bridge exceptions, free
   perpendicular crossings, 180° U-turn ban, bus/water/conduit/IO attachment rules, port item locks.
4. No heavy dependency (OR-Tools, METIS, etc.) in core/WASM without a passing native spike and a
   WASM build/size check. Keep WASM bundle compact and parser format stable.
5. Follow repository rules: small logical commits on a typed branch, tests/benchmarks before PR,
   concise diffs.

---

## 4. Target architecture

```text
Runtime split
  WASM (interactive, seconds)         CLI (deep refine, minutes; optional local/remote service)
  - adaptive move portfolio           - ILS/memetic multistart, island MT
  - H0 cluster moves + windows        - H1 multilevel coarsen -> block -> detail (gated)
  - incremental router                - negotiated/targeted routing cadence (gated)
  - budget/seed/checkpoint            - full LP/pylon/final negotiation + exact finalize
            |                                     |
            +-------- OptimizerSession -----------+
                             |
Proposal/search layer
  SA core + MovePortfolio (radius/neighbors/bandit operators)
  + generalized rigid cluster moves + overlapping-window LNS (H0)
  + reheat / ILS / elite archive + LP & pylon as operators
Routing layer
  FastGreedy tiered (pattern -> bounded weighted/Hadlock -> exact A*)
   -> failure taxonomy & telemetry
   -> targeted rip-up/reroute (stuck/final/cadence)
   -> negotiated congestion PathFinder-style (coarse/final cadence only)
   -> ExactFinalize (hard legality + objective compare + verifyRouting)
Adaptive effort controller
  Top-K + Top-P + Kmax + tau for candidate ordering/batching + Phase 1->2->3 escalation
Hierarchy (gated)
  H1 coarsen -> macro block layout -> uncoarsen -> detailed SA/LP + exact routing
  H2 bounded Pareto cluster configs (only if H1/benchmarks show it pays)
```

---

## 5. Roadmap

### P0 — Benchmarks, telemetry and coupled fixtures (start; ~1–2 days)

- Keep E0 as a smoke fixture; add the V≈100 suite (Valley coupled recipe-verified, Wolong dual-layer
  coupled, decoupled multi-line stress) under `tests/benchmarks/` as non-required/diagnostic until
  calibrated. Use real `recipeId`/item outputs-inputs and port rules; deterministic seeds; no
  `manual_link` for new recipe fixtures.
- Add telemetry counters (no behavior change): failure taxonomy (`PortsInvalid`, `ExitsBlocked`,
  `CappedByBudget`, `MidGridBlocked`, `PortSetTruncated`, `BlockedByOtherRoutes`), A* expansions,
  affected nets per move, Stage-1c/Stage-3 fallback rates, cache hits, per-phase wall time.
- Execution gates: E1 (runtime/valid/unrouted scaling), E2 (bottleneck split), E3 (port/effort
  policy), E4 (cluster/boundary sensitivity). Definitions and thresholds in §6.
- Suggested fixture generator: deterministic recipe-aware packing, run
  `benchmark-utils.mjs::validateCaseRecipeIntegrity` and preflight overlap/OOB/power/route checks.

### P1 — Scale-ready search and incremental routing (highest ROI; ~1 week)

1. **Incremental router hardening** (`Router.h`, `RouterInternal.h`, `IncrementalRouter.cpp`,
   `CompactorSA*.cpp`):
   - Index failed nets spatially for Stage-1c instead of scanning all M nets per move; skip
     proven-cut nets; use `provenCut`/limited-search flags.
   - Avoid resetting `incRouter` on MT sync unless topology or grid changed; prefer incremental
     rebuild and avoid full `routes_` copies on fallback.
   - Bound/disable Stage-3 full `routeAll` in the SA hot loop; escalate only when the move is
     plausibly acceptable and budget permits; degrade to energy-budget abort otherwise.
   - Deduplicate source/destination exits; fix >32-destination handling and port-array ≥32 parity.
   - Make RouteCache occupancy/dependency-aware or leave it out of the hot path; never reuse stale
     routes (the recent invariant fix must remain intact).
2. **Move portfolio + H0 search leap** (`CompactorSAPerturb.cpp`, `CompactorSA*.cpp`):
   - Temperature/geometry-adaptive MOVE radius and neighbor/port-aligned candidates; restrict SWAP
     to same-type/connected/similar-footprint nodes; bandit/UCB weights over operators.
   - Generalize `tryWolongBusClusterMove` to rigid translation/rotation of connected net-graph
     clusters built from the interaction/recipe graph; skip IO/bus/pylon-coupled rotations.
   - Overlapping-window LNS (6–16 connected nodes, boundary/halo fixed, destroy→timed local SA/LP→
     accept by exact energy + incremental routing); slide/overlap windows so no fixed seams; no
     permanent macro boundary.
   - Reheat + ILS/memetic outer loop (perturb elite → short SA → LP/pylon polish → accept/replace)
     using existing snapshot/restore/LP/pylon operators; add temperature/penalty normalization vs V.
   - MT islands/replica exchange (per-worker temperatures, periodic elite migration) instead of one
     global temperature; keep global-best behavior selectable.
3. **Ordering and port assignment**: port-scarcity/failure/congestion-aware net ordering; joint
   min-cost port assignment/matching before A* to resolve used-port and item-lock contention;
   measure against current MultiSourceTarget.
4. **Cheap performance**: spatial hash/bbox checks in LP/validation overlaps; incremental pylon
   coverage; warm-start routes around LP probes; trim state/frames copies.
5. **Adaptive effort controller (the chat's Top-K/Top-P idea, adapted):**
   - Keep default `MultiSourceTarget` exhaustive over unique valid ports (it already searches all
     ports in one A*; truncating ports can silently return a suboptimal route). Use Top-K/Top-P/Kmax/τ
     for candidate ordering/batching (pairwise pair lists, >32-destination batches, move/operator
     candidate ordering) and for a Phase 1→2→3 escalation policy:
     Phase 1 fast capped A* → on limited-search/cap failure Phase 2 expand cap/ports → Phase 3
     valid-route fallback only on route-induced blockage; distinguish proven infeasible from capped.
   - Adopt only if E3 shows success within −1%, bends ≤+5%, length ≤+3%, with ≥20% wall or ≥30%
     expansion improvement; otherwise drop port micro-tuning.

Gates for P1: E1/E2/E3 pass; valid ≥4/5 on coupled fixtures; no regression of
`npm run benchmark:router` (incremental ≥1.25× speedup, unrouted sum guard) or existing scale cases.

### P2 — Multi-net routing leap (gated on failure taxonomy; ~1 week)

- **FastGreedy tiered search**: pattern fast path → bounded weighted A*/Hadlock detour-bounded
  expansion (one shared search core parameterized by legality/cost) → exact A*. Deterministic
  expansion caps; keep exact result parity when uncapped.
- **Targeted rip-up/reroute**: owner-driven worklist on failures; limit rip-up to conflicting nets
  (plus deterministic widening on stall); replace full restarts/Stage-3 where possible; account
  for port leases/used masks and undo logs; preserve rollback parity.
- **Negotiated congestion (PathFinder-style)**: present+historical costs over same-axis occupancy,
  turn blocks and port resources; **free perpendicular crossings stay free**; bounded deterministic
  iterations/work budget; used only as a coarse/final repair or `--routing negotiated|thorough` CLI
  mode, not per SA move; always finish through `ExactFinalize` + `verifyRouting`; keep greedy
  baseline as fallback. Include ports in negotiation (port capacity is often the scarce resource).
- **Do not merge nets into shared physical trunks/Steiner trees**: Endfield requires explicit
  splitter/converger facilities for merging, and most nets are 2-terminal; use ordering/corridor
  reservation instead. FLUTE/RSMT is deferred.
- Gate: proceed only if `MidGridBlocked`/route-induced blockage is a material failure share and
  targeted rip-up or negotiation improves valid rate/fallback rate/moves-per-second on E1/E2
  fixtures; otherwise invest in port/building assignment instead.

### P3 — Hierarchical / multilevel (gated by E4; ~1–2 weeks)

- **H1 coarsen → macro block layout → uncoarsen → detail refine**:
  - Cluster extraction from SCC-condensed recipe graph (atomic seed loops, exclude dismantler
    recycling) + net/interaction graph (net edges, shared pylons, IO/bus/conduit, dynamic depot),
    using bridges/articulation/biconnected components and modularity as **proposals**, with overlap/
    halo around shared items. Global nodes (IO loaders, bus, conduits, exterior pumps, depot pool)
    stay at the global layer.
  - Coarse level uses simplified wire/overlap/power/IO proxies (no exact routing) for block
    placement; uncoarsen with boundary nets restored and exactly routed, then global SA/LP/H0 refine.
  - Macro abstraction is not a fixed rectangle with fixed ports: expose boundary ports, corridor
    reservations, pylon demand and port/item contracts; reject/reroute merges that fail; fall back
    to flat SA if merge validity regresses.
  - Native CLI orchestration first; keep global exact oracle and auto-shrink/LP.
- **H2 bounded Pareto cluster configs** only if H1/E4 shows abstraction pays: keep a small
  nondominated set per cluster (internal cost, footprint, interface/corridor/power contract); cap
  front size and validate merges exactly.
- **E5 native CP-SAT/MIP spike** (offline only, no core dependency): pylon/IO/Depot assignment or
  3–5-unit cluster finalization. Proceed only if ≤60 s / ≤2 GB on a 20-facility subproblem and ≥3%
  gain or a rescue of otherwise infeasible layouts; WASM remains out of scope.
- Kill criteria: cross-cluster nets >30%, stitched+polish area >+10%, valid <4/5, or boundary
  sensitivity fragile → remain flat with H0/P1/P2.

### P4 — Hybrid runtime and product surface (parallel after P1; ~2–3 days)

- **WASM coarse interactive**: explicit wall/iteration budget, seed, atomic best-valid checkpoint,
  progress phase/percent, pause/resume; throttle live-frame routing/stats serialization; one worker
  command at a time (avoid `exportLayoutJson` mid-optimization). Default ST; pthread MT only with
  crossOriginIsolated and bounded memory.
- Raise `Defaults::GUI_MAX_GRID_SIZE` (currently 50) or restrict V≈100 layouts to CLI/import mode;
  verify WASM memory at 8 threads / 200 nets.
- **CLI deep refine**: `--seed`, `--budget-ms`, `--resume/--warm-start`, `--routing thorough|negotiated`,
  multistart/ILS options; emit provenance (engine version, seed, budget, coarse vs deep) in JSON.
  Checkpoint JSON from WASM is accepted via the existing layout load path.
- Optional local/remote refine service via the existing swappable `OptimizerBackend`
  (`web/src/engine/backend.ts`); no browser process spawning.
- Tests: deterministic seed/resume parity, WASM smoke, resume compatibility, scale regression.

---

## 6. Validation gates and benchmark design

Use 3–5 trials with fixed seeds (add seed configuration first), report median/p95/worst, valid rate,
area (bbox), energy components, routed/unrouted, failure taxonomy, fallback/affected-net stats,
expansions, moves/s and peak RSS. Keep new V≈100 cases diagnostic/non-required until calibrated.

| Experiment | Purpose | Go signal | Kill / re-scope |
|---|---|---|---|
| E0 (done) | Smoke + count scaling | 106-node fixture integrity OK, valid, routed 110/110, ST ≤120 s | >180 s / invalid |
| E1 | Scaling matrix (25/50/100/150 fac × densities × loose/tight grids, ST/MT-4) | 100–150 net ST ≤90 s, MT-4 ≤60 s, valid ≥4/5, tight unrouted ≤0.5%, scaling exponent ≤1.6 | >180 s, valid ≤2/5, unrouted >2%, exponent ≥2 |
| E2 | Bottleneck decomposition (routing/validation/LP/shrink/telemetry) | one phase ≥60% and addressable | no phase ≥20% (redo) or already ≤10 s valid |
| E3 | Port/effort policy: MultiSourceTarget vs fixed K vs Top-P escalation | route success ≥ baseline −1%, bends ≤+5%, length ≤+3%, wall ≥20% or expansions ≥30% better | no gain without >2% route loss; Top-P non-binding |
| E4 | Cluster extraction/boundary sensitivity on real layouts | 2–5 clusters, cut ≤20% nets, stitched valid ≥4/5, area ≤+5%, wall ≤0.67× | cut >30%, area >+10%, valid <4/5 |
| E5 | Offline CP-SAT/MIP feasibility | 20-fac ≤60 s / ≤2 GB, ≥3% gain or rescue | otherwise drop |

Direct follow-ups after E0: run E1 with a coupled recipe-verified 100-facility fixture (not two
disconnected copies); measure failure taxonomy on tight grids; then E2/E3/E4 in order.

---

## 7. Assumptions and risks to verify

| Rank | Risk / false assumption | Mitigation / verification |
|---|---|---|
| P0 | Spatial separability is false: pylon reach spans ~12+ cells, IO lines are global, bus/water/conduit and dynamic Depot rewiring couple everything | Measure interaction graph/cut width in E1/E4; H0 overlapping windows first; global nodes in global layer; no fixed macro rectangles |
| P0 | Macro rectangles fight the bbox-area objective and interlocking free-space pockets | Treat hierarchy as coarse proposal over exact model; fallback to flat SA; gate E4; no strict partition |
| P0 | Recipe graph is cyclic, not a DAG (218-recipe dismantler SCC + 8 loops) | SCC condensation, exclude dismantlers, treat seed/powder loops atomic; test on real presets |
| P1 | Top-K/Top-P port pruning is redundant/unsafe against exact all-port MultiSourceTarget | Use as effort escalation/ordering/top-K batches; never truncate exact mode silently; E3 gate |
| P1 | Negotiated congestion breaks incremental assumptions and targets the wrong bottleneck (ports/exits vs cells) | Failure taxonomy first; coarse/final cadence only; include port contention; deterministic undo; fallback to greedy; skip if cell congestion not material |
| P1 | CP-SAT dependency/WASM size and open-boundary routing mismatch | Native-only E5 spike; no dependency in core/WASM; exact router still validates |
| P1 | Benchmarks are unrepresentative (≤53 nodes, mostly `manual_link`, no seeds, frozen baselines) | Add recipe-verified coupled V100 fixtures with seeds/trials/diagnostic thresholds; recalibrate on hardware |
| P1 | Runtime/product constraints: GUI grid cap 50, WASM ST fallback without SharedArrayBuffer, memory caps, no CLI runner in browser | Raise cap or CLI-only V≈100; budget/seed/checkpoint APIs; hybrid coarse-WASM + deep-CLI; memory test |
| P1 | Incremental router scale cost: Stage-1c scans all failed nets, Stage-3 full fallback, `incRouter.reset()` on MT sync, state copies | P1 hardening + telemetry; budget-aware fallback; keep exact finalization separate |
| P2 | Surrogate/congestion estimates mismatch exact routing/energy | Calibrate against exact oracle; never replace exact acceptance; keep exact route evaluation for accepted moves |

---

## 8. Explicit non-goals / deferred ideas

- Strict recipe-DAG partition into independent macro rectangles with fixed interfaces (blocked by
  cycles, global coupling, bbox interlocking).
- Top-K/Top-P port sampling as the default in `MultiSourceTarget` mode (it already searches all
  valid ports in one A*; truncation can silently lose optimal/feasible routes).
- CP-SAT/MIP in the core engine or WASM before a native E5 spike; OR-Tools as a required dependency.
- Negotiated congestion or rip-up on every SA move (coarse/final cadence only unless measured).
- Merging multiple logical nets into shared physical trunks/Steiner trees (game needs explicit
  splitter/converger facilities; 2-terminal nets dominate).
- Penalizing crossings/intersections or changing energy weights without updating energy accounting
  and benchmarks; crossings are currently legal and free.
- Reusing stale `RouteCache` entries without local occupancy invalid assumption validation.

---

## 9. References (selected)

- PathFinder: McMurchie & Ebeling, FPGA 1995 — https://cecs.uci.edu/~papers/compendium94-03/papers/1995/fpga95/pdffiles/6a.pdf
- Revisiting PathFinder (order dependence): https://doi.org/10.1145/3490422.3502356
- NTHU-Route history-based congestion routing: https://www.cecs.uci.edu/~papers/aspdac08/pdf/p232_3A-2.pdf
- Hadlock, Networks 1977: https://doi.org/10.1002/net.3230070404
- FLUTE rectilinear Steiner tree (TCAD 2007): https://doi.org/10.1109/tcad.2007.907068
- METIS (multilevel partitioning): https://doi.org/10.1137/S1064827595287997
- KaHIP user guide: https://arxiv.org/abs/1311.1714 ; KaHyPar: https://doi.org/10.1145/3529090
- LNS chapter: https://doi.org/10.1007/978-3-319-91086-4_4 ; ALNS survey: https://doi.org/10.1016/j.cor.2022.105903
- ILS framework: https://doi.org/10.1007/978-1-4419-1665-5_12
- Hierarchical facility layout (Tam & Li 1991): https://doi.org/10.1080/00207549108930055
- OR-Tools CP-SAT: https://developers.google.com/optimization/cp/cp_solver

## 10. Key code anchors

- Search/energy: `engine/src/optimizer/CompactorSA.h`, `CompactorSA.cpp`, `CompactorSAPerturb.cpp`,
  `CompactorSAMetrics.cpp`, `CompactorMT.cpp`, `CompactorLP*.cpp`, `PylonManager.cpp`
- Router: `engine/src/optimizer/Router.h`, `Router.cpp`, `RouterInternal.h`, `RouterVerify.cpp`,
  `IncrementalRouter.cpp`, `Router.h` (`RouterOptions`, `NetMeta::FailKind`)
- Constraints/IO: `engine/src/core/{FacilityNode.h,IOLineConfig.h,LogicNet.h,GameData.h}`,
  `engine/src/optimizer/{ConstraintGeometry.cpp,WolongGeometry.cpp,StateHelpers.h}`
- Runtime/API: `engine/src/wasm/WasmBindings.cpp`, `web/src/engine/{optimizer.worker.ts,protocol.ts,backend.ts}`,
  `engine/src/cli/{Arguments.cpp,HeadlessRunner.cpp}`
- Benchmarks: `tests/benchmarks/{scale-cases.json,run-scale-benchmarks.mjs,benchmark-utils.mjs,RouterBenchmark.cpp}`
