import assert from 'node:assert/strict';
import createEndfieldModule from '../../web/generated/wasm/endfield_wasm.js';

async function main() {
  const mod = await createEndfieldModule();
  const opt = new mod.WasmOptimizer();

  try {
    // 1. Verify embedded GameData catalog & C++-computed port geometry
    const catalog = JSON.parse(opt.getCatalogJson());
    assert.equal(catalog.facilities.length, 24, 'Expected 24 facilities from data/facilities.json');
    assert.ok(catalog.counts.recipes > 100, 'Expected recipes to be loaded');
    assert.ok(catalog.counts.items > 100, 'Expected items to be loaded');

    const subPac = catalog.facilities.find((f) => f.id === 'ITEM_PORT_SP_HUB_1');
    assert.ok(subPac, 'Sub PAC facility should exist');
    assert.equal(subPac.inputPorts.length, 14, 'Sub PAC should have 14 input ports');
    assert.equal(subPac.outputPorts.length, 6, 'Sub PAC should have 6 output ports');

    const converger = catalog.facilities.find((f) => f.id === 'ITEM_LOG_CONVERGER');
    assert.equal(converger.inputPorts.length, 3, 'Converger should have 3 inputs');
    assert.equal(converger.outputPorts.length, 1, 'Converger should have 1 output');

    const splitter = catalog.facilities.find((f) => f.id === 'ITEM_LOG_SPLITTER');
    assert.equal(splitter.inputPorts.length, 1, 'Splitter should have 1 input');
    assert.equal(splitter.outputPorts.length, 3, 'Splitter should have 3 outputs');

    // 2. Verify interactive edits (add, move, rotate, connect, IO line)
    opt.initEmpty(20, 20);
    const id0 = opt.addFacility('ITEM_PORT_FURNANCE_1', 1, 1);
    const id1 = opt.addFacility('ITEM_PORT_GRINDER_1', 8, 1);
    const id2 = opt.addFacility('ITEM_PORT_POWER_DIFFUSER_1', 5, 5);
    assert.equal(opt.addConnection(id0, 0, id1, 0), true, 'Connection should succeed');
    assert.equal(opt.rotateFacility(id1), true, 'Rotate should succeed');
    assert.equal(opt.moveFacility(id2, 5, 6), true, 'Move should succeed');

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

    const exported = opt.exportLayoutJson();
    assert.ok(exported.length > 0, 'Exported layout JSON must be non-empty');

    // Verify reload produces identical validity & dimensions
    assert.equal(opt.loadLayoutJson(exported), true, 'Reloading exported JSON should succeed');
    const reloaded = JSON.parse(opt.getStateJson(true));
    assert.equal(reloaded.stats.isValid, true, 'Reloaded layout should remain valid');
    assert.equal(reloaded.grid.width, finalState.grid.width);
    assert.equal(reloaded.grid.height, finalState.grid.height);

    console.log(
      `WASM smoke test PASSED: valid=${finalState.stats.isValid}, grid=${finalState.grid.width}x${finalState.grid.height}, energy=${finalState.stats.energy}`,
    );
  } finally {
    opt.delete();
  }
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});
