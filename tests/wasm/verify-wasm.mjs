import assert from 'node:assert/strict';
import { existsSync } from 'node:fs';
import { resolve } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';
import createEndfieldModule from '../../web/generated/wasm/endfield_wasm.js';

const FACILITY_IMAGES_DIR = resolve(
  fileURLToPath(new URL('../../web/public/images/facilities', import.meta.url)),
);
const THREADED_WASM_JS = resolve(
  fileURLToPath(new URL('../../web/generated/wasm/endfield_wasm_threads.js', import.meta.url)),
);

/**
 * Verifies physical validity of all routed paths returned by the WASM engine:
 * orthogonal unit steps, zero 180-degree U-turns, no building collisions,
 * H|V orthogonal crossing & turn exclusivity per transport layer, and exact bend count.
 */
function assertRoutedPathsPhysicallyValid(state) {
  const { grid, nodes, routedNets } = state;
  const beltBuilding = new Set();
  const pipeBuilding = new Set();
  for (const n of nodes) {
    const w = n.rotation === 90 || n.rotation === 270 ? n.baseH : n.baseW;
    const h = n.rotation === 90 || n.rotation === 270 ? n.baseW : n.baseH;
    const blocksBelt = n.typeId !== 'ITEM_LOG_CONNECTOR';
    const blocksPipe = n.typeId !== 'ITEM_LOG_PIPE_CONNECTOR';
    for (let y = n.y; y < n.y + h; y++) {
      for (let x = n.x; x < n.x + w; x++) {
        const key = `${x},${y}`;
        if (blocksBelt) beltBuilding.add(key);
        if (blocksPipe) pipeBuilding.add(key);
      }
    }
  }

  // bitmask per cell & layer: 1=H, 2=V, 4=TURN
  const occBelt = new Map();
  const occPipe = new Map();

  for (const r of routedNets) {
    if (!r.success) continue;
    assert.ok(Array.isArray(r.path) && r.path.length >= 2, `Route ${r.netIdx} must have >=2 path points`);
    assert.equal(r.path.length, r.length, `Route ${r.netIdx} length metadata mismatch`);

    if (r.transport === 'conduit') {
      assert.equal(r.path.length, 2, `Conduit route ${r.netIdx} must have 2 endpoint markers`);
      assert.equal(r.bends, 0, `Conduit route ${r.netIdx} must have 0 bends`);
      assert.equal(r.intersections, 0, `Conduit route ${r.netIdx} must have 0 intersections`);
      continue;
    }

    const isPipe = r.transport === 'pipe';
    const bld = isPipe ? pipeBuilding : beltBuilding;
    const occ = isPipe ? occPipe : occBelt;
    let bends = 0;

    for (let i = 1; i + 1 < r.path.length; i++) {
      const [px, py] = r.path[i - 1];
      const [cx, cy] = r.path[i];
      const [nx, ny] = r.path[i + 1];

      assert.ok(cx >= 0 && cx < grid.width && cy >= 0 && cy < grid.height, `Route ${r.netIdx} cell OOB`);
      const inDx = cx - px;
      const inDy = cy - py;
      const outDx = nx - cx;
      const outDy = ny - cy;
      assert.equal(Math.abs(inDx) + Math.abs(inDy), 1, `Route ${r.netIdx} non-unit step in`);
      assert.equal(Math.abs(outDx) + Math.abs(outDy), 1, `Route ${r.netIdx} non-unit step out`);
      assert.ok(!(inDx + outDx === 0 && inDy + outDy === 0), `Route ${r.netIdx} 180-degree U-turn`);

      const key = `${cx},${cy}`;
      assert.ok(!bld.has(key), `Route ${r.netIdx} collides with building at ${key}`);

      const prevMask = occ.get(key) ?? 0;
      assert.equal(prevMask & 4, 0, `Route ${r.netIdx} collides with TURN cell at ${key}`);

      const inAxis = inDx !== 0 ? 1 : 2;
      const outAxis = outDx !== 0 ? 1 : 2;
      if (inAxis !== outAxis) {
        bends++;
        assert.equal(prevMask, 0, `Route ${r.netIdx} placed turn on occupied cell ${key}`);
        occ.set(key, 1 | 2 | 4);
      } else {
        assert.equal(prevMask & inAxis, 0, `Route ${r.netIdx} parallel collision at ${key}`);
        occ.set(key, prevMask | inAxis);
      }
    }
    assert.equal(bends, r.bends, `Route ${r.netIdx} bend count mismatch`);
  }
}

async function main() {
  const mod = await createEndfieldModule();
  const opt = new mod.WasmOptimizer();

  try {
    // 1. Verify embedded GameData catalog & C++-computed port geometry
    const catalog = JSON.parse(opt.getCatalogJson());
    assert.equal(catalog.supportsParallel, false, 'ST WASM build must report supportsParallel=false');
    assert.equal(catalog.defaults.initialTemp, 5, 'Expected default initialTemp=5');
    assert.equal(catalog.defaults.maxInitialTemp, 10, 'Expected GUI maxInitialTemp=10');
    assert.ok(
      Math.abs(catalog.defaults.coolingRate - 0.9995) < 1e-6,
      `Expected default coolingRate=0.9995, got ${catalog.defaults.coolingRate}`,
    );
    assert.equal(catalog.facilities.length, 50, 'Expected 50 v1.5 facilities from data/facilities.json');
    assert.equal(catalog.counts.recipes, 320, 'Expected 320 v1.5 recipes to be loaded');
    assert.equal(catalog.counts.items, 210, 'Expected 210 v1.5 items to be loaded');

    const subPac = catalog.facilities.find((f) => f.id === 'ITEM_PORT_SP_HUB_1');
    assert.ok(subPac, 'PAC facility should exist');
    assert.equal(subPac.displayName, 'Protocol Automation-Core (PAC)', 'PAC English displayName should load from data/lang/en.json');
    assert.equal(subPac.inputPorts.length, 14, 'PAC should have 14 input ports');
    assert.equal(subPac.outputPorts.length, 6, 'PAC should have 6 output ports');

    // Verify embedded localization tables (en, ko, ja, zh-Hans, zh-Hant) keyed by uppercase IDs
    for (const code of ['en', 'ko', 'ja', 'zh-Hans', 'zh-Hant']) {
      assert.ok(catalog.locales && catalog.locales[code], `Expected ${code} locale in catalog`);
      assert.equal(Object.keys(catalog.locales[code].facilities).length, 50, `Expected 50 ${code} facility translations`);
      assert.equal(Object.keys(catalog.locales[code].items).length, 210, `Expected 210 ${code} item translations`);
    }
    assert.equal(catalog.locales.ko.facilities.ITEM_PORT_FURNANCE_1, '정련로');
    assert.equal(catalog.locales.ja.facilities.ITEM_PORT_FURNANCE_1, '精錬炉');
    assert.equal(catalog.locales['zh-Hans'].facilities.ITEM_PORT_FURNANCE_1, '精炼炉');
    assert.equal(catalog.locales['zh-Hant'].facilities.ITEM_PORT_FURNANCE_1, '精煉爐');
    assert.equal(catalog.locales.ko.items.ITEM_ORIGINIUM_ORE, '오리지늄 광물');

    // Verify every facility in the catalog has a corresponding PNG icon in web/public/images/facilities/
    for (const f of catalog.facilities) {
      assert.ok(
        existsSync(resolve(FACILITY_IMAGES_DIR, `${f.id}.png`)),
        `Missing PNG facility image asset for ${f.id}`,
      );
    }

    const crucible = catalog.facilities.find((f) => f.id === 'ITEM_PORT_MIX_POOL_1');
    assert.ok(crucible, 'Reactor Crucible should exist');
    assert.equal(crucible.wolongOnly, true, 'Reactor Crucible should be tagged wolongOnly');
    assert.equal(crucible.conveyorInputPorts.length, 2, 'Crucible should have 2 belt inputs');
    assert.equal(crucible.waterPipeInputPorts.length, 2, 'Crucible should have 2 pipe inputs');
    assert.equal(crucible.waterPipeOutputPorts.length, 2, 'Crucible should have 2 pipe outputs');

    const wolongOnlyCount = catalog.facilities.filter((f) => f.wolongOnly).length;
    assert.equal(wolongOnlyCount, 29, 'Expected exactly 29 wolongOnly facilities');
    assert.equal(catalog.constants.udPipeMaxDistance, 300, 'Expected udPipeMaxDistance=300');

    const pipeSplitter = catalog.facilities.find((f) => f.id === 'ITEM_LOG_PIPE_SPLITTER');
    assert.ok(pipeSplitter, 'Pipe Splitter should exist');
    assert.equal(pipeSplitter.waterPipeInputPorts.length, 1, 'Pipe Splitter should have 1 pipe input');
    assert.equal(pipeSplitter.waterPipeOutputPorts.length, 3, 'Pipe Splitter should have 3 pipe outputs');

    const converger = catalog.facilities.find((f) => f.id === 'ITEM_LOG_CONVERGER');
    assert.equal(converger.inputPorts.length, 3, 'Converger should have 3 inputs');
    assert.equal(converger.outputPorts.length, 1, 'Converger should have 1 output');

    const splitter = catalog.facilities.find((f) => f.id === 'ITEM_LOG_SPLITTER');
    assert.equal(splitter.inputPorts.length, 1, 'Splitter should have 1 input');
    assert.equal(splitter.outputPorts.length, 3, 'Splitter should have 3 outputs');

    // 2. Verify interactive edits (add, move, rotate, connect, belt/pipe isolation)
    opt.initEmpty(20, 20);
    const id0 = opt.addFacility('ITEM_PORT_FURNANCE_1', 1, 1);
    const id1 = opt.addFacility('ITEM_PORT_GRINDER_1', 8, 1);
    const id2 = opt.addFacility('ITEM_PORT_POWER_DIFFUSER_1', 5, 5);
    assert.equal(opt.addConnection(id0, 0, id1, 0), true, 'Belt connection should succeed');
    // Refining Unit output index 3 is a pipe port; Grinder input 0 is a belt port -> must fail
    assert.equal(opt.addConnection(id0, 3, id1, 0), false, 'Mismatched pipe->belt connection must fail');
    assert.equal(opt.rotateFacility(id1), true, 'Rotate should succeed');
    assert.equal(opt.moveFacility(id2, 5, 6), true, 'Move should succeed');

    // 2b. Verify Valley IV blocks fluid facilities, while Wolong allows them + water-pipe routing
    const pumpId = opt.addFacility('ITEM_PORT_PUMP_1', 1, 10);
    const crucibleId = opt.addFacility('ITEM_PORT_MIX_POOL_1', 8, 9);
    const valleyBlockedState = JSON.parse(opt.getStateJson(false));
    assert.equal(valleyBlockedState.ioLines.region, 'valley_iv');
    assert.ok(valleyBlockedState.stats.regionPenalty > 0, 'Valley IV must penalize fluid facilities');
    assert.equal(valleyBlockedState.stats.isValid, false, 'Valley IV with fluid facilities must be invalid');
    assert.ok(
      valleyBlockedState.diagnostics.illegalRegionNodeIds.includes(pumpId) &&
        valleyBlockedState.diagnostics.illegalRegionNodeIds.includes(crucibleId),
      'Diagnostics must identify illegal Valley IV fluid facilities',
    );

    opt.setRegionMode('wolong');
    assert.equal(opt.addConnection(pumpId, 0, crucibleId, 0), false, 'Pipe->belt on Crucible must fail');
    assert.equal(opt.addConnection(pumpId, 0, crucibleId, 2), true, 'Pipe->pipe on Crucible should succeed');
    const pipeState = JSON.parse(opt.getStateJson(true));
    assert.equal(pipeState.ioLines.region, 'wolong');
    assert.equal(pipeState.stats.regionPenalty, 0, 'Wolong allows fluid facilities');
    assert.equal(pipeState.nets.length, 2);
    assert.equal(pipeState.nets[1].transport, 'pipe', 'Pipe connection should serialize transport=pipe');
    assert.equal(pipeState.routedNets[1].transport, 'pipe', 'Routed pipe net should carry transport=pipe');
    assert.equal(opt.removeFacility(pumpId), true);
    assert.equal(opt.removeFacility(crucibleId), true);
    opt.setRegionMode('valley_iv');

    // 2c. Verify facility pinning API and state serialization
    assert.equal(opt.setFacilityPinned(9999, true), false, 'Pinning unknown node ID must fail');
    assert.equal(opt.setFacilityPinned(id0, true), true, 'Pinning id0 should succeed');
    assert.equal(opt.setFacilityPinned(id0, true), true, 'Pinning already-pinned id0 should be a no-op');
    const preOptState = JSON.parse(opt.getStateJson(false));
    const prePinned0 = preOptState.nodes.find((n) => n.id === id0);
    assert.ok(prePinned0, 'Pinned id0 should exist in state.nodes');
    assert.equal(prePinned0.pinned, true, 'id0 should have pinned=true');
    for (const n of preOptState.nodes) {
      if (n.id !== id0) {
        assert.equal(n.pinned, false, `Unpinned node ${n.id} should have pinned=false`);
      }
    }

    // 3. Verify ST-SA optimization + compact live frame + export/reload round-trip
    assert.equal(
      opt.setOptionsJson(JSON.stringify({ maxIterations: 2000, autoShrink: true, enableLP: true })),
      true,
    );
    opt.startSingleThread();
    let sawLiveFrame = false;
    let finished = false;
    while (!finished) {
      const step = JSON.parse(opt.stepOptimization(200, false));
      if (!sawLiveFrame && step.isOptimizing) {
        const frame = JSON.parse(opt.getLiveFrameJson());
        assert.equal(frame.poses.length, 3, 'Live frame should include 3 compact poses');
        assert.ok(Array.isArray(frame.nets), 'ST-SA live frame should include nets array');
        assert.equal(frame.nets.length, 1, 'ST-SA live frame should include 1 net entry');
        assert.ok(Array.isArray(frame.routedNets), 'ST-SA live frame should include routedNets array');
        assert.equal(frame.routedNets.length, 1, 'ST-SA live frame should include 1 routedNet entry');
        sawLiveFrame = true;
      }
      finished = step.finished || !step.isOptimizing;
    }

    const finalState = JSON.parse(opt.getStateJson(true));
    assert.equal(finalState.stats.isValid, true, `Expected valid layout, got ${JSON.stringify(finalState.stats)}`);
    assert.equal(finalState.diagnostics.overlappingNodeIds.length, 0);
    assert.equal(finalState.diagnostics.oobNodeIds.length, 0);
    assert.equal(finalState.diagnostics.unpoweredNodeIds.length, 0);
    assert.equal(finalState.routedNets.length, 1, 'Expected 1 routed net');
    assert.equal(finalState.routedNets[0].success, true, 'Expected successful routing');
    assertRoutedPathsPhysicallyValid(finalState);

    const postPinned0 = finalState.nodes.find((n) => n.id === id0);
    assert.ok(postPinned0, 'id0 should exist after ST-SA + LP');
    assert.equal(postPinned0.pinned, true, 'id0 should remain pinned=true after ST-SA + LP');
    assert.equal(postPinned0.x, prePinned0.x, 'Pinned id0 x must remain unchanged across ST-SA + LP');
    assert.equal(postPinned0.y, prePinned0.y, 'Pinned id0 y must remain unchanged across ST-SA + LP');
    assert.equal(postPinned0.rotation, prePinned0.rotation, 'Pinned id0 rotation must remain unchanged across ST-SA + LP');
    for (const n of finalState.nodes) {
      if (n.id !== id0) {
        assert.equal(n.pinned, false, `Unpinned node ${n.id} should remain pinned=false after ST-SA + LP`);
      }
    }

    const exported = opt.exportLayoutJson();
    assert.ok(exported.length > 0, 'Exported layout JSON must be non-empty');

    // Verify reload produces identical validity, dimensions, and pinned pose
    assert.equal(opt.loadLayoutJson(exported), true, 'Reloading exported JSON should succeed');
    const reloaded = JSON.parse(opt.getStateJson(true));
    assert.equal(reloaded.stats.isValid, true, 'Reloaded layout should remain valid');
    assert.equal(reloaded.grid.width, finalState.grid.width);
    assert.equal(reloaded.grid.height, finalState.grid.height);
    assertRoutedPathsPhysicallyValid(reloaded);

    const reloadedPinned0 = reloaded.nodes.find((n) => n.id === id0);
    assert.ok(reloadedPinned0, 'id0 should exist after JSON reload');
    assert.equal(reloadedPinned0.pinned, true, 'Pinned flag must survive JSON export/reload round-trip');
    assert.equal(reloadedPinned0.x, prePinned0.x, 'Reloaded pinned id0 x must remain unchanged');
    assert.equal(reloadedPinned0.y, prePinned0.y, 'Reloaded pinned id0 y must remain unchanged');
    assert.equal(reloadedPinned0.rotation, prePinned0.rotation, 'Reloaded pinned id0 rotation must remain unchanged');
    for (const n of reloaded.nodes) {
      if (n.id !== id0) {
        assert.equal(n.pinned, false, `Reloaded unpinned node ${n.id} should remain pinned=false`);
      }
    }

    // Verify unpinning back to false
    assert.equal(opt.setFacilityPinned(id0, false), true, 'Unpinning id0 should succeed');
    const unpinnedState = JSON.parse(opt.getStateJson(false));
    assert.equal(
      unpinnedState.nodes.find((n) => n.id === id0)?.pinned,
      false,
      'id0 should be unpinned=false after setFacilityPinned(id0, false)',
    );

    // 4. Multi-facility Wolong dual-layer (conveyor + water pipe + exterior pump + underground conduit + Depot Bus)
    opt.initEmpty(24, 18);
    opt.setRegionMode('wolong');
    assert.equal(
      opt.setWolongConfigJson(JSON.stringify({ waterSides: [false, false, false, true], maxBusPorts: 1, maxBusSections: 12 })),
      true,
    );
    const fPump = opt.addFacility('ITEM_PORT_PUMP_1', -3, 8);
    const fInlet = opt.addFacility('ITEM_PORT_UDPIPE_LOADER_1', 0, 8);
    const fOutlet = opt.addFacility('ITEM_PORT_UDPIPE_UNLOADER_2', 6, 7);
    const fCruc = opt.addFacility('ITEM_PORT_MIX_POOL_1', 11, 7);
    const fClean = opt.addFacility('ITEM_PORT_LIQUID_CLEANER_1', 18, 8);
    const fBusPort = opt.addFacility('ITEM_PORT_LOG_HONGS_BUS_SOURCE', 1, 1);
    const fBusSec = opt.addFacility('ITEM_PORT_LOG_HONGS_BUS', 5, 1);
    opt.rotateFacility(fBusSec); // 8x4 horizontal bus section touching port
    const fUnloader = opt.addFacility('ITEM_PORT_UNLOADER_1', 6, 5); // bottom edge of bus section, facing South
    opt.addFacility('ITEM_PORT_POWER_DIFFUSER_2', 13, 3);
    opt.addFacility('ITEM_PORT_POWER_DIFFUSER_2', 16, 13);

    assert.equal(opt.addConnection(fPump, 0, fInlet, 0), true);
    const zeroGapState = JSON.parse(opt.getStateJson(true));
    assert.equal(zeroGapState.routedNets.length, 1, 'Expected 1 pipe route for 0-gap pump -> inlet');
    assert.equal(zeroGapState.routedNets[0].success, true, '0-gap exterior pump -> boundary inlet must route');
    assert.equal(zeroGapState.routedNets[0].path.length, 2, '0-gap exterior pump -> boundary inlet must use direct 2-point attachment');
    assertRoutedPathsPhysicallyValid(zeroGapState);

    assert.equal(opt.addConduitLink(fInlet, fOutlet), true, 'Cross-tier Single Inlet -> Manifold Outlet must succeed');
    assert.equal(opt.addConduitLink(fInlet, fOutlet), false, 'Duplicate 1-to-1 conduit link must fail');
    assert.equal(opt.addConnection(fOutlet, 0, fCruc, 2), true);
    assert.equal(opt.addConnection(fCruc, 2, fClean, 0), true);
    assert.equal(opt.addConnection(fUnloader, 0, fCruc, 0), true);

    // Verify Depot Loader/Unloader spanning across both Bus Port (1,1 4x4) and Bus Section (5,1 8x4)
    const fSpanLoader = opt.addFacility('ITEM_PORT_LOADER_1', 3, 0); // top edge spanning Port (3,1),(4,1) + Section (5,1)
    const spanState = JSON.parse(opt.getStateJson(false));
    assert.equal(spanState.stats.busPenalty, 0, 'Spanning Depot Loader across Port + Section must have 0 busPenalty');
    assert.ok(
      !spanState.diagnostics.invalidBusNodeIds.includes(fSpanLoader),
      'Spanning Depot Loader must not appear in invalidBusNodeIds',
    );
    opt.removeFacility(fSpanLoader);

    assert.equal(
      opt.setOptionsJson(JSON.stringify({ maxIterations: 3000, autoShrink: true, enableLP: true, enableDynamicPorts: true })),
      true,
    );
    opt.startSingleThread();
    let multiFinished = false;
    while (!multiFinished) {
      const step = JSON.parse(opt.stepOptimization(200, false));
      multiFinished = step.finished || !step.isOptimizing;
    }
    const multiState = JSON.parse(opt.getStateJson(true));
    assert.equal(multiState.stats.isValid, true, `Wolong multi-facility layout must be valid: ${JSON.stringify(multiState.stats)}`);
    assert.equal(multiState.stats.oob, 0, 'Exterior pump must be OOB-exempt');
    assert.equal(multiState.stats.waterPenalty, 0, 'Exterior pump must satisfy West water side');
    assert.equal(multiState.stats.busPenalty, 0, 'Depot Bus Port + Section + Unloader must be valid');
    assert.equal(multiState.stats.conduitPenalty, 0, 'Underground conduit link must be valid');
    assert.ok(
      multiState.diagnostics.activeBusNodeIds.includes(fBusPort) &&
        multiState.diagnostics.activeBusNodeIds.includes(fBusSec),
      'Diagnostics must report active Wolong bus nodes',
    );
    assert.equal(multiState.diagnostics.invalidBusNodeIds.length, 0);
    assert.equal(multiState.diagnostics.invalidWaterNodeIds.length, 0);
    assert.equal(multiState.diagnostics.invalidConduitNetIndices.length, 0);
    assert.equal(multiState.routedNets.length, 5);
    assert.ok(multiState.routedNets.every((r) => r.success), 'All 5 Wolong nets (belt + pipe + conduit) must succeed');
    assertRoutedPathsPhysicallyValid(multiState);

    // Export/reload round-trip for Wolong region, waterSides, and conduit transport
    const wolongExport = opt.exportLayoutJson();
    assert.equal(opt.loadLayoutJson(wolongExport), true);
    const wolongReloaded = JSON.parse(opt.getStateJson(true));
    assert.equal(wolongReloaded.ioLines.region, 'wolong');
    assert.deepEqual(wolongReloaded.ioLines.waterSides, [false, false, false, true]);
    assert.equal(wolongReloaded.stats.isValid, true);
    assert.equal(wolongReloaded.nets.filter((n) => n.transport === 'conduit').length, 1);

    // Unlink conduit check
    assert.equal(opt.removeConduitLinksForNode(fInlet), true);
    const afterUnlink = JSON.parse(opt.getStateJson(false));
    assert.equal(afterUnlink.nets.filter((n) => n.transport === 'conduit').length, 0);

    // 5. Auto-manage pylons (default false, starvation bootstrap + undo, and excess pruning)
    assert.equal(catalog.defaults.autoManagePylons, false, 'autoManagePylons must default to false');
    opt.initEmpty(18, 18);
    const defaultOptsState = JSON.parse(opt.getStateJson(false));
    assert.equal(defaultOptsState.options.autoManagePylons, false);
    const apA = opt.addFacility('ITEM_PORT_FURNANCE_1', 2, 2);
    const apB = opt.addFacility('ITEM_PORT_GRINDER_1', 9, 2);
    assert.equal(opt.addConnection(apA, 0, apB, 0), true);
    assert.equal(
      opt.setOptionsJson(
        JSON.stringify({
          maxIterations: 1200,
          autoShrink: true,
          enableLP: true,
          enableDynamicPorts: true,
          autoManagePylons: true,
        }),
      ),
      true,
    );
    opt.startSingleThread();
    let apSummary = null;
    let apFinished = false;
    while (!apFinished) {
      const step = JSON.parse(opt.stepOptimization(200, false));
      if (step.finished) apSummary = step.summary;
      apFinished = step.finished || !step.isOptimizing;
    }
    const apStarveState = JSON.parse(opt.getStateJson(true));
    assert.equal(apStarveState.stats.isValid, true, 'Auto-pylon starvation run must finish valid');
    assert.equal(apStarveState.stats.powerPenalty, 0);
    assert.ok((apSummary?.pylonsAdded ?? 0) >= 1, 'Expected at least 1 auto-added pylon');
    assert.equal(
      apStarveState.nodes.filter((n) => n.typeId === catalog.constants.pylonId).length,
      1,
      'Valley IV starvation run should settle on 1 Electric Pylon',
    );
    assertRoutedPathsPhysicallyValid(apStarveState);

    // Undo restores original 0-pylon layout
    opt.undo();
    const afterUndoState = JSON.parse(opt.getStateJson(false));
    assert.equal(afterUndoState.nodes.length, 2, 'Undo must restore pre-optimization 0-pylon nodes');

    // Excess pruning: 2 unpinned pylons around 2 nearby facilities -> pruned to 1
    opt.initEmpty(18, 14);
    const epA = opt.addFacility('ITEM_PORT_FURNANCE_1', 2, 4);
    const epB = opt.addFacility('ITEM_PORT_GRINDER_1', 8, 4);
    opt.addFacility('ITEM_PORT_POWER_DIFFUSER_1', 2, 1);
    opt.addFacility('ITEM_PORT_POWER_DIFFUSER_1', 12, 1);
    assert.equal(opt.addConnection(epA, 0, epB, 0), true);
    opt.startSingleThread();
    let epSummary = null;
    let epFinished = false;
    while (!epFinished) {
      const step = JSON.parse(opt.stepOptimization(200, false));
      if (step.finished) epSummary = step.summary;
      epFinished = step.finished || !step.isOptimizing;
    }
    const epFinalState = JSON.parse(opt.getStateJson(true));
    assert.equal(epFinalState.stats.isValid, true, 'Auto-pylon excess prune run must finish valid');
    assert.ok((epSummary?.pylonsRemoved ?? 0) >= 1, 'Expected at least 1 excess pylon removed');
    assert.equal(
      epFinalState.nodes.filter((n) => n.typeId === catalog.constants.pylonId).length,
      1,
      'Excess pylons should be pruned down to 1',
    );
    assertRoutedPathsPhysicallyValid(epFinalState);

    // 6. Unified Depot IO pool symmetry (Unloader <-> PAC reassignment + live nets + undo + round-trip)
    opt.initEmpty(28, 22);
    opt.setIOLineConfig(28, 22);
    const dPac = opt.addFacility('ITEM_PORT_SP_HUB_1', 16, 10);
    const dUnl = opt.addFacility('ITEM_PORT_UNLOADER_1', 0, 0);
    const dFurn = opt.addFacility('ITEM_PORT_FURNANCE_1', 11, 13);
    const dPylon = opt.addFacility('ITEM_PORT_POWER_DIFFUSER_1', 12, 9);
    assert.equal(opt.addConnection(dUnl, 0, dFurn, 0), true);
    for (const id of [dPac, dUnl, dFurn, dPylon]) {
      assert.equal(opt.setFacilityPinned(id, true), true);
    }
    assert.equal(
      opt.setOptionsJson(
        JSON.stringify({
          initialTemp: 5,
          coolingRate: 0.995,
          maxIterations: 400,
          autoShrink: false,
          enableLP: false,
          enableDynamicPorts: true,
          autoManagePylons: false,
        }),
      ),
      true,
    );
    opt.startSingleThread();
    let dFinished = false;
    while (!dFinished) {
      const step = JSON.parse(opt.stepOptimization(100, false));
      dFinished = step.finished || !step.isOptimizing;
    }
    const depotFinal = JSON.parse(opt.getStateJson(true));
    assert.equal(depotFinal.stats.isValid, true, 'Depot IO symmetry layout must be valid');
    assert.equal(depotFinal.nets[0].srcId, dPac, 'SA should reassign far Unloader net onto adjacent PAC');
    assertRoutedPathsPhysicallyValid(depotFinal);
    const depotExport = opt.exportLayoutJson();
    assert.equal(opt.loadLayoutJson(depotExport), true);
    const depotReload = JSON.parse(opt.getStateJson(true));
    assert.equal(depotReload.nets[0].srcId, dPac, 'Reassigned Depot IO net must survive JSON round-trip');

    console.log(
      `WASM smoke test PASSED: valid=${finalState.stats.isValid}, grid=${finalState.grid.width}x${finalState.grid.height}, energy=${finalState.stats.energy}, wolongGrid=${multiState.grid.width}x${multiState.grid.height}`,
    );
  } finally {
    opt.delete();
  }

  const requireThreads = process.argv.includes('--require-threads');
  await verifyThreadedWasm(requireThreads);
}

async function verifyThreadedWasm(requireThreads) {
  if (!existsSync(THREADED_WASM_JS)) {
    if (requireThreads) {
      throw new Error(`Missing threaded WASM module: ${THREADED_WASM_JS}`);
    }
    console.log('Threaded WASM smoke test SKIPPED (endfield_wasm_threads.js not built)');
    return;
  }

  const { default: createThreadedModule } = await import(pathToFileURL(THREADED_WASM_JS).href);
  const mod = await createThreadedModule();
  const opt = new mod.WasmOptimizer();

  try {
    const catalog = JSON.parse(opt.getCatalogJson());
    assert.equal(catalog.supportsParallel, true, 'Threaded WASM build must report supportsParallel=true');

    // 1. Pinned 3-facility MT-SA run with live frame polling
    opt.initEmpty(20, 20);
    const id0 = opt.addFacility('ITEM_PORT_FURNANCE_1', 1, 1);
    const id1 = opt.addFacility('ITEM_PORT_GRINDER_1', 8, 1);
    opt.addFacility('ITEM_PORT_POWER_DIFFUSER_1', 5, 5);
    assert.equal(opt.addConnection(id0, 0, id1, 0), true);
    assert.equal(opt.setFacilityPinned(id0, true), true);

    const preState = JSON.parse(opt.getStateJson(false));
    const prePinned0 = preState.nodes.find((n) => n.id === id0);
    assert.ok(prePinned0, 'Pinned id0 should exist before MT-SA');

    assert.equal(
      opt.setOptionsJson(JSON.stringify({ maxIterations: 2000, autoShrink: true, enableLP: true })),
      true,
    );
    opt.startParallel(2, 2000);

    const deadlineMs = performance.now() + 30000;
    let sawLiveFrame = false;
    let finished = false;
    while (!finished) {
      if (performance.now() >= deadlineMs) {
        throw new Error('Threaded WASM MT-SA timed out after 30s');
      }
      await new Promise((r) => setTimeout(r, 20));
      const step = JSON.parse(opt.stepOptimization(50, false));
      if (!sawLiveFrame && step.isOptimizing) {
        const frame = JSON.parse(opt.getLiveFrameJson());
        assert.equal(frame.poses.length, 3, 'MT-SA live frame should include 3 poses');
        assert.ok(Array.isArray(frame.nets), 'MT-SA live frame should include nets array');
        assert.equal(frame.nets.length, 1, 'MT-SA live frame should include 1 net entry');
        assert.ok(Array.isArray(frame.routedNets), 'MT-SA live frame should include routedNets array');
        assert.equal(frame.routedNets.length, 1, 'MT-SA live frame should include 1 routedNet entry');
        sawLiveFrame = true;
      }
      finished = step.finished || !step.isOptimizing;
    }

    const finalState = JSON.parse(opt.getStateJson(true));
    assert.equal(finalState.stats.isValid, true, `Expected valid MT-SA layout, got ${JSON.stringify(finalState.stats)}`);
    assert.equal(finalState.routedNets.length, 1);
    assert.equal(finalState.routedNets[0].success, true);
    assertRoutedPathsPhysicallyValid(finalState);

    const postPinned0 = finalState.nodes.find((n) => n.id === id0);
    assert.ok(postPinned0);
    assert.equal(postPinned0.pinned, true);
    assert.equal(postPinned0.x, prePinned0.x);
    assert.equal(postPinned0.y, prePinned0.y);
    assert.equal(postPinned0.rotation, prePinned0.rotation);

    // 2. MT-SA early abort test
    opt.startParallel(4, 100000);
    await new Promise((r) => setTimeout(r, 50));
    opt.stopOptimization();
    const abortedState = JSON.parse(opt.getStateJson(true));
    assert.equal(abortedState.stats.isOptimizing, false);
    assert.equal(abortedState.stats.isParallelRunning, false);
    assert.equal(abortedState.nodes.length, 3);

    console.log(
      `Threaded WASM MT-SA smoke test PASSED: valid=${finalState.stats.isValid}, grid=${finalState.grid.width}x${finalState.grid.height}, energy=${finalState.stats.energy}, sawLiveFrame=${sawLiveFrame}`,
    );
  } finally {
    opt.delete();
  }
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});
