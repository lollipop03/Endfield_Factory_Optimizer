import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { execFileSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import createEndfieldModule from '../../web/generated/wasm/endfield_wasm.js';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const repoRoot = path.resolve(__dirname, '../..');

function parseArgs(argv) {
  let suitePath = path.join(__dirname, 'cases.json');
  let nativeCliPath = null;

  for (let i = 0; i < argv.length; i++) {
    if (argv[i] === '--suite' && argv[i + 1]) {
      suitePath = path.resolve(argv[++i]);
    } else if (argv[i] === '--native-cli' && argv[i + 1]) {
      nativeCliPath = path.resolve(argv[++i]);
    }
  }
  return { suitePath, nativeCliPath };
}

function verifyNativeRoundTrip(nativeCliPath, exportedJson, caseName) {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), `efo-bench-${caseName}-`));
  const inFile = path.join(tmpDir, 'wasm_out.json');
  const outFile = path.join(tmpDir, 'cli_out.json');
  try {
    fs.writeFileSync(inFile, exportedJson, 'utf8');
    execFileSync(
      nativeCliPath,
      ['--headless', '--input', inFile, '--output', outFile, '--iterations', '100'],
      { cwd: repoRoot, stdio: 'pipe', timeout: 15000 },
    );
    const cliResult = JSON.parse(fs.readFileSync(outFile, 'utf8'));
    const valid = Boolean(cliResult?.optimizerState?.currentState?.isValid);
    return { ok: valid, detail: valid ? 'OK' : 'CLI output invalid' };
  } catch (err) {
    return { ok: false, detail: err instanceof Error ? err.message : String(err) };
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
}

async function main() {
  const { suitePath, nativeCliPath } = parseArgs(process.argv.slice(2));
  const suite = JSON.parse(fs.readFileSync(suitePath, 'utf8'));
  const mod = await createEndfieldModule();
  const opt = new mod.WasmOptimizer();

  const rows = [];
  let failures = 0;

  try {
    for (const tc of suite.cases) {
      opt.initEmpty(tc.initialGrid.width, tc.initialGrid.height);
      const loaded = opt.loadLayoutJson(JSON.stringify(tc.layout));
      if (!loaded) {
        failures++;
        rows.push({
          name: tc.name,
          elapsedMs: 0,
          iterations: 0,
          valid: false,
          box: 'N/A',
          area: 'N/A',
          bench: `${tc.benchmark.maxArea}`,
          cliCheck: 'SKIP',
          status: 'FAIL (load)',
        });
        continue;
      }

      // Restore initial grid dimensions (loadLayoutJson uses saved grid if present)
      opt.setGridDimensions(tc.initialGrid.width, tc.initialGrid.height, false);
      opt.setOptionsJson(JSON.stringify(tc.options));

      const startMs = performance.now();
      const deadlineMs = startMs + tc.timeLimitMs;
      opt.startSingleThread();

      let timedOut = false;
      let finished = false;
      while (!finished) {
        if (performance.now() >= deadlineMs) {
          timedOut = true;
          opt.stopOptimization();
          opt.applyBestValid();
          break;
        }
        const step = JSON.parse(opt.stepOptimization(50, false));
        finished = step.finished || !step.isOptimizing;
      }
      const elapsedMs = Math.round(performance.now() - startMs);

      const finalState = JSON.parse(opt.getStateJson(true));
      const { grid, stats, routedNets } = finalState;
      const area = grid.width * grid.height;

      // Check 1: Validity (zero overlap/OOB/unrouted/unpowered/IO penalties + all routes succeeded + long-side Valley IO)
      const allRoutesOk = routedNets.every((r) => r.success);
      const isWolong = finalState.ioLines?.region === 'wolong';
      const northLen = finalState.ioLines?.lengths?.[1] ?? 0;
      const westLen = finalState.ioLines?.lengths?.[3] ?? 0;
      let ioLongSideOk = true;
      if (!isWolong && (northLen > 0 || westLen > 0)) {
        for (const n of finalState.nodes) {
          if (n.typeId !== 'ITEM_PORT_LOADER_1' && n.typeId !== 'ITEM_PORT_UNLOADER_1') continue;
          const w = n.rotation === 90 || n.rotation === 270 ? n.baseH : n.baseW;
          const h = n.rotation === 90 || n.rotation === 270 ? n.baseW : n.baseH;
          const onNorth = northLen > 0 && n.y === 0 && w >= h && n.x >= 0 && n.x + w <= northLen;
          const onWest = westLen > 0 && n.x === 0 && h >= w && n.y >= 0 && n.y + h <= westLen;
          if (!onNorth && !onWest) {
            ioLongSideOk = false;
            break;
          }
        }
      }
      const isValid = Boolean(stats.isValid) && allRoutesOk && ioLongSideOk;

      // Check 2: Box size <= benchmark (area + optional width/height bounds)
      const areaOk = area <= tc.benchmark.maxArea;
      const widthOk = tc.benchmark.maxWidth === undefined || grid.width <= tc.benchmark.maxWidth;
      const heightOk = tc.benchmark.maxHeight === undefined || grid.height <= tc.benchmark.maxHeight;
      const boxOk = areaOk && widthOk && heightOk;

      // Optional native CLI round-trip compatibility check
      let cliOk = true;
      let cliLabel = 'N/A';
      if (nativeCliPath) {
        const exported = opt.exportLayoutJson();
        const cliRes = verifyNativeRoundTrip(nativeCliPath, exported, tc.name);
        cliOk = cliRes.ok;
        cliLabel = cliRes.ok ? 'PASS' : `FAIL (${cliRes.detail})`;
      }

      const passed = isValid && boxOk && cliOk;
      if (!passed) failures++;

      const reasons = [];
      if (!isValid) {
        reasons.push(
          `invalid(ov=${stats.overlap},oob=${stats.oob},unr=${stats.unrouted},pwr=${stats.powerPenalty},io=${stats.ioLinePenalty})`,
        );
      }
      if (!boxOk) {
        reasons.push(
          `box ${grid.width}x${grid.height}(${area}) > max ${tc.benchmark.maxWidth ?? '*'}x${tc.benchmark.maxHeight ?? '*'}(${tc.benchmark.maxArea})`,
        );
      }
      if (!cliOk) reasons.push(`cli:${cliLabel}`);

      rows.push({
        name: tc.name,
        elapsedMs: `${elapsedMs}/${tc.timeLimitMs}ms${timedOut ? '*' : ''}`,
        iterations: stats.iteration,
        valid: isValid ? 'PASS' : 'FAIL',
        box: `${grid.width}x${grid.height}`,
        area: `${area} <= ${tc.benchmark.maxArea}`,
        cliCheck: cliLabel,
        status: passed ? 'PASS' : `FAIL: ${reasons.join('; ')}`,
      });
    }
  } finally {
    opt.delete();
  }

  console.log('\n=== Endfield WASM Optimization Benchmark Report ===');
  console.table(rows);

  if (failures > 0) {
    console.error(`\nBenchmark FAILED: ${failures}/${rows.length} case(s) failed.`);
    process.exit(1);
  }
  console.log(`\nBenchmark PASSED: all ${rows.length} case(s) valid and within box-size benchmarks.`);
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});
