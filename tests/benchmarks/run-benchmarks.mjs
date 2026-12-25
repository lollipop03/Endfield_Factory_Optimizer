import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { execFileSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import createEndfieldModule from '../../web/generated/wasm/endfield_wasm.js';
import {
  checkPinnedPreserved,
  checkValleyIOLongSide,
  computeMedian,
  computePercentile,
  computeTotalBends,
  computeTotalRoutedLength,
  deriveTrialSeed,
  loadGameCatalog,
  resolveMinValidTrials,
  validateCaseRecipeIntegrity,
} from './benchmark-utils.mjs';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const repoRoot = path.resolve(__dirname, '../..');

function parseArgs(argv) {
  let suitePath = path.join(__dirname, 'cases.json');
  let nativeCliPath = null;
  let caseFilter = null;
  let trialsOverride = null;
  let seedOverride = null;
  let benchmarkJsonPath = null;
  let timeScale = 1;

  for (let i = 0; i < argv.length; i++) {
    if (argv[i] === '--suite' && argv[i + 1]) {
      suitePath = path.resolve(argv[++i]);
    } else if (argv[i] === '--native-cli' && argv[i + 1]) {
      nativeCliPath = path.resolve(argv[++i]);
    } else if (argv[i] === '--case' && argv[i + 1]) {
      caseFilter = argv[++i];
    } else if (argv[i] === '--trials' && argv[i + 1]) {
      const parsed = Number.parseInt(argv[++i], 10);
      if (!Number.isNaN(parsed) && parsed >= 1) trialsOverride = parsed;
    } else if (argv[i] === '--seed' && argv[i + 1]) {
      const parsed = Number.parseInt(argv[++i], 10);
      if (!Number.isNaN(parsed) && parsed >= 0) seedOverride = parsed;
    } else if (argv[i] === '--benchmark-json' && argv[i + 1]) {
      benchmarkJsonPath = path.resolve(argv[++i]);
    } else if (argv[i] === '--time-scale' && argv[i + 1]) {
      const parsed = Number.parseFloat(argv[++i]);
      if (!Number.isNaN(parsed) && parsed > 0) timeScale = parsed;
    }
  }
  return { suitePath, nativeCliPath, caseFilter, trialsOverride, seedOverride, benchmarkJsonPath, timeScale };
}

function verifyNativeRoundTrip(nativeCliPath, exportedJson, caseName, inputNodes, wasmArea) {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), `efo-bench-${caseName}-`));
  const inFile = path.join(tmpDir, 'wasm_out.json');
  const outFile = path.join(tmpDir, 'cli_out.json');
  try {
    fs.writeFileSync(inFile, exportedJson, 'utf8');
    execFileSync(
      nativeCliPath,
      ['--headless', '--allow-invalid', '--input', inFile, '--output', outFile, '--iterations', '100'],
      { cwd: repoRoot, stdio: 'pipe', timeout: 20000 },
    );
    const cliResult = JSON.parse(fs.readFileSync(outFile, 'utf8'));
    const cur = cliResult?.optimizerState?.currentState ?? {};
    const valid = Boolean(cur.isValid);
    if (!valid) return { ok: false, detail: 'CLI output invalid' };
    const cliArea = (cur.gridWidth ?? 0) * (cur.gridHeight ?? 0);
    if (wasmArea > 0 && cliArea > wasmArea) {
      return { ok: false, detail: `CLI area ${cliArea} > WASM area ${wasmArea}` };
    }
    const pinCheck = checkPinnedPreserved(inputNodes, cliResult.nodes);
    if (!pinCheck.ok) return { ok: false, detail: pinCheck.detail };
    return { ok: true, detail: 'OK' };
  } catch (err) {
    return { ok: false, detail: err instanceof Error ? err.message : String(err) };
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
}

async function main() {
  const { suitePath, nativeCliPath, caseFilter, trialsOverride, seedOverride, benchmarkJsonPath, timeScale } = parseArgs(
    process.argv.slice(2),
  );
  const suite = JSON.parse(fs.readFileSync(suitePath, 'utf8'));
  const catalog = loadGameCatalog(repoRoot);
  const selectedCases = caseFilter
    ? suite.cases.filter((c) => c.name === caseFilter)
    : suite.cases;

  if (selectedCases.length === 0) {
    console.error(`No WASM benchmark cases matched filter: ${caseFilter}`);
    process.exit(1);
  }

  const mod = await createEndfieldModule();
  const opt = new mod.WasmOptimizer();

  const rows = [];
  const jsonResults = [];
  let failures = 0;

  try {
    for (const tc of selectedCases) {
      const integrity = validateCaseRecipeIntegrity(tc, catalog);
      if (!integrity.ok) {
        failures++;
        rows.push({
          name: tc.name,
          trials: `${trialsOverride ?? tc.trials ?? 1}`,
          elapsedMs: 'N/A',
          valid: 'FAIL',
          medBox: 'N/A',
          medArea: 'N/A',
          worstArea: `N/A <= ${tc.benchmark.maxArea}`,
          cliCheck: 'SKIP',
          status: `FAIL (schema): ${integrity.errors.slice(0, 2).join('; ')}`,
        });
        continue;
      }

      const trials = trialsOverride ?? tc.trials ?? 1;
      const effectiveTimeLimitMs = Math.round(tc.timeLimitMs * timeScale);
      const trialResults = [];
      let loadFailed = false;

      for (let t = 0; t < trials; t++) {
        opt.initEmpty(tc.initialGrid.width, tc.initialGrid.height);
        const loaded = opt.loadLayoutJson(JSON.stringify(tc.layout));
        if (!loaded) {
          loadFailed = true;
          break;
        }

        // Restore initial grid dimensions (loadLayoutJson uses saved grid if present)
        opt.setGridDimensions(tc.initialGrid.width, tc.initialGrid.height, false);
        const caseSeed = deriveTrialSeed(seedOverride ?? tc.options?.seed ?? -1, t);
        opt.setOptionsJson(JSON.stringify(caseSeed >= 0 ? { ...tc.options, seed: caseSeed } : tc.options));

        const startMs = performance.now();
        const deadlineMs = startMs + effectiveTimeLimitMs;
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

        // Check 1: Validity (zero penalties + all routes succeeded + Valley IO long-side + pinned preserved)
        const allRoutesOk = routedNets.every((r) => r.success);
        const ioLongSideOk = checkValleyIOLongSide(finalState);
        const pinCheck = checkPinnedPreserved(tc.layout.nodes, finalState.nodes);
        const isValid = Boolean(stats.isValid) && allRoutesOk && ioLongSideOk && pinCheck.ok;

        // Check 2: Per-trial bounding box & time limits
        const areaOk = area <= tc.benchmark.maxArea;
        const widthOk = tc.benchmark.maxWidth === undefined || grid.width <= tc.benchmark.maxWidth;
        const heightOk = tc.benchmark.maxHeight === undefined || grid.height <= tc.benchmark.maxHeight;
        const boxOk = areaOk && widthOk && heightOk;
        const timeOk = !timedOut && elapsedMs <= effectiveTimeLimitMs;

        const reasons = [];
        if (!isValid) {
          if (!pinCheck.ok) {
            reasons.push(pinCheck.detail);
          } else if (!ioLongSideOk) {
            reasons.push('valley-io-orientation');
          } else {
            reasons.push(
              `invalid(ov=${stats.overlap},oob=${stats.oob},unr=${stats.unrouted},pwr=${stats.powerPenalty},io=${stats.ioLinePenalty})`,
            );
          }
        }
        if (!boxOk) {
          reasons.push(
            `box ${grid.width}x${grid.height}(${area}) > max ${tc.benchmark.maxWidth ?? '*'}x${tc.benchmark.maxHeight ?? '*'}(${tc.benchmark.maxArea})`,
          );
        }
        if (!timeOk) {
          reasons.push(
            `time ${elapsedMs}ms > ${effectiveTimeLimitMs}ms${timedOut ? ' (timeout)' : ''}`,
          );
        }

        const exportedJson = nativeCliPath ? opt.exportLayoutJson() : null;
        trialResults.push({
          seed: caseSeed,
          elapsedMs,
          timedOut,
          iterations: stats.iteration,
          isValid,
          pinOk: pinCheck.ok,
          width: grid.width,
          height: grid.height,
          area,
          routedLength: computeTotalRoutedLength(routedNets),
          bends: computeTotalBends(routedNets),
          boxOk,
          timeOk,
          reasons,
          exportedJson,
        });
      }

      if (loadFailed || trialResults.length === 0) {
        failures++;
        rows.push({
          name: tc.name,
          trials: `0/${trials}`,
          elapsedMs: 'N/A',
          valid: 'FAIL',
          medBox: 'N/A',
          medArea: 'N/A',
          worstArea: `N/A <= ${tc.benchmark.maxArea}`,
          cliCheck: 'SKIP',
          status: 'FAIL (load)',
        });
        continue;
      }

      const validTrials = trialResults.filter((r) => r.isValid);
      const validCount = validTrials.length;
      const requiredValid = resolveMinValidTrials(tc.benchmark.minValidTrials, trialResults.length);
      const validOk = validCount >= requiredValid;
      const allPinsOk = trialResults.every((r) => r.pinOk);
      const checkedBoxTrials =
        requiredValid === trialResults.length
          ? trialResults
          : validTrials.length > 0
            ? validTrials
            : trialResults;
      const allBoxesOk = checkedBoxTrials.every((r) => r.boxOk);
      const allTimesOk = trialResults.every((r) => r.timeOk);

      const sortedByArea = [...trialResults].sort((a, b) => a.area - b.area);
      const sortedValidByArea = [...validTrials].sort((a, b) => a.area - b.area);
      const sortedCheckedByArea = [...checkedBoxTrials].sort((a, b) => a.area - b.area);
      const medianTrial = sortedByArea[Math.floor(sortedByArea.length / 2)];
      const cliTrial =
        sortedValidByArea.length > 0
          ? sortedValidByArea[Math.floor(sortedValidByArea.length / 2)]
          : medianTrial;
      const medianArea = computeMedian(trialResults.map((r) => r.area));
      const worstArea = sortedCheckedByArea[sortedCheckedByArea.length - 1].area;
      const medianElapsedMs = computeMedian(trialResults.map((r) => r.elapsedMs));
      const maxElapsedMs = Math.max(...trialResults.map((r) => r.elapsedMs));
      const anyTimedOut = trialResults.some((r) => r.timedOut);
      const medianAreaOk =
        tc.benchmark.maxMedianArea === undefined || medianArea <= tc.benchmark.maxMedianArea;
      const effectiveMaxMedianTimeMs =
        tc.maxMedianTimeMs !== undefined ? Math.round(tc.maxMedianTimeMs * timeScale) : undefined;
      const medianTimeOk =
        effectiveMaxMedianTimeMs === undefined || medianElapsedMs <= effectiveMaxMedianTimeMs;

      // Optional native CLI round-trip compatibility check (on median-area valid trial)
      let cliOk = true;
      let cliLabel = 'N/A';
      if (nativeCliPath && cliTrial.exportedJson) {
        const cliRes = verifyNativeRoundTrip(
          nativeCliPath,
          cliTrial.exportedJson,
          tc.name,
          tc.layout.nodes,
          cliTrial.area,
        );
        cliOk = cliRes.ok;
        cliLabel = cliRes.ok ? 'PASS' : `FAIL (${cliRes.detail})`;
      }

      const passed =
        validOk && allPinsOk && allBoxesOk && allTimesOk && medianTimeOk && medianAreaOk && cliOk;
      if (!passed) failures++;

      const reasons = [];
      for (let i = 0; i < trialResults.length; i++) {
        if (trialResults[i].reasons.length > 0) {
          reasons.push(`t${i + 1}:${trialResults[i].reasons.join(',')}`);
        }
      }
      if (!medianTimeOk) {
        reasons.push(`medTime ${medianElapsedMs}ms > ${effectiveMaxMedianTimeMs}ms`);
      }
      if (!medianAreaOk) {
        reasons.push(`medArea ${medianArea} > ${tc.benchmark.maxMedianArea}`);
      }
      if (!cliOk) reasons.push(`cli:${cliLabel}`);

      const medAreaCol =
        tc.benchmark.maxMedianArea !== undefined
          ? `${medianArea} <= ${tc.benchmark.maxMedianArea}`
          : `${medianArea}`;
      const elapsedCol =
        trials > 1
          ? `${medianElapsedMs}m/${maxElapsedMs}x (${effectiveTimeLimitMs}ms)${anyTimedOut ? '*' : ''}`
          : `${maxElapsedMs}/${effectiveTimeLimitMs}ms${anyTimedOut ? '*' : ''}`;

      rows.push({
        name: tc.name,
        trials: `${validCount}/${trials}`,
        elapsedMs: elapsedCol,
        valid: validOk ? 'PASS' : 'FAIL',
        medBox: `${medianTrial.width}x${medianTrial.height}`,
        medArea: medAreaCol,
        worstArea: `${worstArea} <= ${tc.benchmark.maxArea}`,
        cliCheck: cliLabel,
        status: passed ? 'PASS' : `FAIL: ${reasons.join('; ')}`,
      });
      jsonResults.push({
        name: tc.name,
        trials,
        validCount,
        validTrialRate: trials > 0 ? validCount / trials : 0,
        passed,
        seeds: trialResults.map((r) => r.seed),
        p50TimeMs: computePercentile(trialResults.map((r) => r.elapsedMs), 50),
        p95TimeMs: computePercentile(trialResults.map((r) => r.elapsedMs), 95),
        p50Area: computePercentile(trialResults.map((r) => r.area), 50),
        p95Area: computePercentile(trialResults.map((r) => r.area), 95),
        worstArea,
        p50RoutedLength: computePercentile(trialResults.map((r) => r.routedLength), 50),
        p50Bends: computePercentile(trialResults.map((r) => r.bends), 50),
      });
    }
  } finally {
    opt.delete();
  }

  console.log('\n=== Endfield WASM Optimization Benchmark Report ===');
  console.table(rows);

  if (benchmarkJsonPath) {
    fs.mkdirSync(path.dirname(benchmarkJsonPath), { recursive: true });
    fs.writeFileSync(
      benchmarkJsonPath,
      JSON.stringify(
        {
          timestamp: new Date().toISOString(),
          suite: path.relative(repoRoot, suitePath),
          host: { cpus: os.cpus().length, totalMemBytes: os.totalmem() },
          results: jsonResults,
        },
        null,
        2,
      ) + '\n',
      'utf8',
    );
    console.log(`\nWrote benchmark JSON to ${benchmarkJsonPath}`);
  }

  if (failures > 0) {
    console.error(`\nBenchmark FAILED: ${failures}/${rows.length} case(s) failed.`);
    process.exit(1);
  }
  console.log(`\nBenchmark PASSED: all ${rows.length} case(s) valid and within tight baselines.`);
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});
