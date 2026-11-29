import assert from 'node:assert/strict';
import createEndfieldModule from '../../web/generated/wasm/endfield_wasm.js';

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
    assert.equal(catalog.facilities.length, 50, 'Expected 50 v1.5 facilities from data/facilities.json');
    assert.equal(catalog.counts.recipes, 320, 'Expected 320 v1.5 recipes to be loaded');
    assert.equal(catalog.counts.items, 210, 'Expected 210 v1.5 items to be loaded');

    const subPac = catalog.facilities.find((f) => f.id === 'ITEM_PORT_SP_HUB_1');
    assert.ok(subPac, 'PAC facility should exist');
    assert.equal(subPac.inputPorts.length, 14, 'PAC should have 14 input ports');
    assert.equal(subPac.outputPorts.length, 6, 'PAC should have 6 output ports');

    const crucible = catalog.facilities.find((f) => f.id === 'ITEM_PORT_MIX_POOL_1');
    assert.ok(crucible, 'Reactor Crucible should exist');
    assert.equal(crucible.conveyorInputPorts.length, 2, 'Crucible should have 2 belt inputs');
    assert.equal(crucible.waterPipeInputPorts.length, 2, 'Crucible should have 2 pipe inputs');
    assert.equal(crucible.waterPipeOutputPorts.length, 2, 'Crucible should have 2 pipe outputs');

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

    // 2b. Verify water-pipe connection & serialization round-trip
    const pumpId = opt.addFacility('ITEM_PORT_PUMP_1', 1, 10);
    const crucibleId = opt.addFacility('ITEM_PORT_MIX_POOL_1', 8, 9);
    assert.equal(opt.addConnection(pumpId, 0, crucibleId, 0), false, 'Pipe->belt on Crucible must fail');
    assert.equal(opt.addConnection(pumpId, 0, crucibleId, 2), true, 'Pipe->pipe on Crucible should succeed');
    const pipeState = JSON.parse(opt.getStateJson(true));
    assert.equal(pipeState.nets.length, 2);
    assert.equal(pipeState.nets[1].transport, 'pipe', 'Pipe connection should serialize transport=pipe');
    assert.equal(pipeState.routedNets[1].transport, 'pipe', 'Routed pipe net should carry transport=pipe');
    assert.equal(opt.removeFacility(pumpId), true);
    assert.equal(opt.removeFacility(crucibleId), true);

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
        sawLiveFrame = true;
      }
      finished = step.finished || !step.isOptimizing;
    }

    const finalState = JSON.parse(opt.getStateJson(true));
    assert.equal(finalState.stats.isValid, true, `Expected valid layout, got ${JSON.stringify(finalState.stats)}`);
    assert.equal(finalState.routedNets.length, 1, 'Expected 1 routed net');
    assert.equal(finalState.routedNets[0].success, true, 'Expected successful routing');
    assertRoutedPathsPhysicallyValid(finalState);

    const exported = opt.exportLayoutJson();
    assert.ok(exported.length > 0, 'Exported layout JSON must be non-empty');

    // Verify reload produces identical validity & dimensions
    assert.equal(opt.loadLayoutJson(exported), true, 'Reloading exported JSON should succeed');
    const reloaded = JSON.parse(opt.getStateJson(true));
    assert.equal(reloaded.stats.isValid, true, 'Reloaded layout should remain valid');
    assert.equal(reloaded.grid.width, finalState.grid.width);
    assert.equal(reloaded.grid.height, finalState.grid.height);
    assertRoutedPathsPhysicallyValid(reloaded);

    // 4. Multi-facility dual-layer (conveyor + water pipe) incremental SA optimization + physical path verification
    opt.initEmpty(22, 18);
    const fPump = opt.addFacility('ITEM_PORT_PUMP_1', 1, 8);
    const fFurn = opt.addFacility('ITEM_PORT_FURNANCE_1', 8, 1);
    const fCruc = opt.addFacility('ITEM_PORT_MIX_POOL_1', 7, 7);
    const fClean = opt.addFacility('ITEM_PORT_LIQUID_CLEANER_1', 15, 8);
    opt.addFacility('ITEM_PORT_POWER_DIFFUSER_2', 11, 4);
    opt.addFacility('ITEM_PORT_POWER_DIFFUSER_2', 4, 4);
    assert.equal(opt.addConnection(fPump, 0, fCruc, 2), true);
    assert.equal(opt.addConnection(fCruc, 2, fClean, 0), true);
    assert.equal(opt.addConnection(fFurn, 0, fCruc, 0), true);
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
    assert.equal(multiState.stats.isValid, true, `Multi-facility dual-layer layout must be valid: ${JSON.stringify(multiState.stats)}`);
    assert.equal(multiState.routedNets.length, 3);
    assert.ok(multiState.routedNets.every((r) => r.success), 'All 3 dual-layer nets must succeed');
    assertRoutedPathsPhysicallyValid(multiState);

    console.log(
      `WASM smoke test PASSED: valid=${finalState.stats.isValid}, grid=${finalState.grid.width}x${finalState.grid.height}, energy=${finalState.stats.energy}, multiGrid=${multiState.grid.width}x${multiState.grid.height}`,
    );
  } finally {
    opt.delete();
  }
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});
