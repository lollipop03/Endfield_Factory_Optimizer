import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { execFileSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import {
  checkPinnedPreserved,
  checkValleyIOLongSide,
  computeMedian,
  computePercentile,
  computeTightBBoxArea,
  computeTotalBends,
  computeTotalRoutedLength,
  deriveTrialSeed,
  loadGameCatalog,
  resolveMinValidTrials,
  resolveModeThresholds,
  validateCaseRecipeIntegrity,
} from './benchmark-utils.mjs';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const repoRoot = path.resolve(__dirname, '../..');

function parseArgs(argv) {
  let suitePath = path.join(__dirname, 'scale-cases.json');
  let cliPath = path.join(repoRoot, 'build/headless/Endfield_Factory_Optimizer');
  let caseFilter = null;
  let threadsOverride = null;
  let trialsOverride = null;
  let seedOverride = null;
  let benchmarkJsonPath = null;
  let timeScale = 1;
  let requiredOnly = false;

  for (let i = 0; i < argv.length; i++) {
    if (argv[i] === '--suite' && argv[i + 1]) {
      suitePath = path.resolve(argv[++i]);
    } else if (argv[i] === '--cli' && argv[i + 1]) {
      cliPath = path.resolve(argv[++i]);
    } else if (argv[i] === '--case' && argv[i + 1]) {
      caseFilter = argv[++i];
    } else if (argv[i] === '--threads' && argv[i + 1]) {
      threadsOverride = argv[++i]
        .split(',')
        .map((v) => Number.parseInt(v.trim(), 10))
        .filter((v) => !Number.isNaN(v) && v >= 0);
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
    } else if (argv[i] === '--required-only') {
      requiredOnly = true;
    }
  }
  return { suitePath, cliPath, caseFilter, threadsOverride, trialsOverride, seedOverride, benchmarkJsonPath, timeScale, requiredOnly };
}

function runCliCase(cliPath, tc, threads, timeLimitMs, seed) {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), `efo-scale-${tc.name}-t${threads}-`));
  const inFile = path.join(tmpDir, 'input.json');
  const outFile = path.join(tmpDir, 'output.json');

  try {
    fs.writeFileSync(inFile, JSON.stringify(tc.layout), 'utf8');

    const cliArgs = [
      '--headless',
      '--allow-invalid',
      '--input',
      inFile,
      '--output',
      outFile,
      '--width',
      String(tc.initialGrid.width),
      '--height',
      String(tc.initialGrid.height),
      '--iterations',
      String(tc.options.maxIterations),
      '--temp',
      String(tc.options.initialTemp),
      '--cooling',
      String(tc.options.coolingRate),
      '--threads',
      String(threads),
      tc.options.autoShrink ? '--auto-shrink' : '--no-auto-shrink',
      tc.options.enableLP ? '--enable-lp' : '--disable-lp',
      tc.options.enableDynamicPorts ? '--enable-dynamic-ports' : '--disable-dynamic-ports',
    ];
    if (seed >= 0) cliArgs.push('--seed', String(seed));

    const startMs = performance.now();
    execFileSync(cliPath, cliArgs, {
      cwd: repoRoot,
      stdio: 'pipe',
      timeout: timeLimitMs + 15000,
    });
    const elapsedMs = Math.round(performance.now() - startMs);
    const result = JSON.parse(fs.readFileSync(outFile, 'utf8'));
    return { ok: true, elapsedMs, result };
  } catch (err) {
    return {
      ok: false,
      elapsedMs: timeLimitMs,
      error: err instanceof Error ? err.message : String(err),
    };
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
}

function main() {
  const { suitePath, cliPath, caseFilter, threadsOverride, trialsOverride, seedOverride, benchmarkJsonPath, timeScale, requiredOnly } =
    parseArgs(process.argv.slice(2));
  if (!fs.existsSync(cliPath)) {
    console.error(`Native CLI binary not found at: ${cliPath}`);
    console.error('Build it first with: npm run build:cli');
    process.exit(1);
  }

  const suite = JSON.parse(fs.readFileSync(suitePath, 'utf8'));
  const catalog = loadGameCatalog(repoRoot);
  let selectedCases = caseFilter
    ? suite.cases.filter((c) => c.name === caseFilter)
    : suite.cases;
  if (requiredOnly) {
    selectedCases = selectedCases.filter((c) => c.required !== false);
  }

  if (selectedCases.length === 0) {
    console.error(`No scale benchmark cases matched filter: ${caseFilter ?? '(required-only)'}`);
    process.exit(1);
  }

  const hostCpus = os.cpus().length;
  console.log(`Running ${selectedCases.length} native CLI scale case(s) on ${hostCpus} host CPU(s)...`);

  const rows = [];
  const jsonResults = [];
  const timingByCase = new Map();
  let hardFailures = 0;

  for (const tc of selectedCases) {
    const required = tc.required !== false;
    const integrity = validateCaseRecipeIntegrity(tc, catalog);
    if (!integrity.ok) {
      if (required) hardFailures++;
      console.log(
        `  [${required ? 'FAIL' : 'DIAG'}] ${tc.name}: schema/recipe validation failed (${integrity.errors.join('; ')})`,
      );
      rows.push({
        name: tc.name,
        size: `${tc.layout.nodes.length}n/${tc.layout.nets.length}e`,
        mode: 'ALL',
        trials: '0/0',
        elapsedMs: 'N/A',
        valid: 'FAIL',
        medBox: 'N/A',
        medArea: 'N/A',
        worstArea: `N/A <= ${tc.benchmark.maxArea}`,
        status: `FAIL (schema): ${integrity.errors.slice(0, 2).join('; ')}`,
      });
      continue;
    }

    const threadModes = threadsOverride ?? tc.threadModes ?? [0, 4];
    const trials = trialsOverride ?? tc.trials ?? 1;

    for (const threads of threadModes) {
      const modeLabel = threads > 0 ? `MT-${threads}` : 'ST';
      const rawThresholds = resolveModeThresholds(tc, modeLabel);
      const thresholds = {
        ...rawThresholds,
        timeLimitMs: Math.round(rawThresholds.timeLimitMs * timeScale),
        maxMedianTimeMs:
          rawThresholds.maxMedianTimeMs !== undefined
            ? Math.round(rawThresholds.maxMedianTimeMs * timeScale)
            : undefined,
      };
      const trialRuns = [];

      for (let t = 0; t < trials; t++) {
        const caseSeed = deriveTrialSeed(seedOverride ?? tc.options?.seed ?? -1, t);
        const run = runCliCase(cliPath, tc, threads, thresholds.timeLimitMs, caseSeed);
        if (!run.ok) {
          trialRuns.push({
            ok: false,
            seed: caseSeed,
            elapsedMs: run.elapsedMs,
            isValid: false,
            gridW: 0,
            gridH: 0,
            area: Infinity,
            tightBBoxArea: Infinity,
            routedLength: 0,
            bends: 0,
            areaOk: false,
            boxOk: false,
            timeOk: false,
            reasons: [`exec(${run.error})`],
            penalties: run.error,
          });
          continue;
        }

        const cur = run.result.optimizerState?.currentState ?? {};
        const routes = run.result.optimizerState?.currentRouting ?? [];
        const allRoutesOk = routes.length === tc.layout.nets.length && routes.every((r) => r.success);
        const ioLongSideOk = checkValleyIOLongSide(run.result);
        const pinCheck = checkPinnedPreserved(tc.layout.nodes, run.result.nodes);
        const isValid = Boolean(cur.isValid) && allRoutesOk && ioLongSideOk && pinCheck.ok;

        const gridW = cur.gridWidth ?? 0;
        const gridH = cur.gridHeight ?? 0;
        const area = gridW * gridH;
        const tightBBoxArea = computeTightBBoxArea(run.result.nodes);
        const routedLength = computeTotalRoutedLength(routes);
        const bends = computeTotalBends(routes);
        const areaOk = area > 0 && area <= thresholds.maxArea;
        const widthOk = thresholds.maxWidth === undefined || gridW <= thresholds.maxWidth;
        const heightOk = thresholds.maxHeight === undefined || gridH <= thresholds.maxHeight;
        const boxOk = areaOk && widthOk && heightOk;
        const timeOk = run.elapsedMs <= thresholds.timeLimitMs;

        const reasons = [];
        if (!isValid) {
          if (!pinCheck.ok) {
            reasons.push(pinCheck.detail);
          } else if (!ioLongSideOk) {
            reasons.push('valley-io-orientation');
          } else {
            reasons.push(
              `invalid(ov=${cur.overlap ?? '?'},oob=${cur.outOfBounds ?? '?'},unr=${cur.unrouted ?? '?'},pwr=${cur.powerPenalty ?? '?'},io=${cur.ioLinePenalty ?? '?'})`,
            );
          }
        }
        if (!boxOk) {
          reasons.push(
            `box ${gridW}x${gridH}(${area}) > max ${thresholds.maxWidth ?? '*'}x${thresholds.maxHeight ?? '*'}(${thresholds.maxArea})`,
          );
        }
        if (!timeOk) {
          reasons.push(`time ${run.elapsedMs}ms > ${thresholds.timeLimitMs}ms`);
        }

        trialRuns.push({
          ok: true,
          seed: caseSeed,
          elapsedMs: run.elapsedMs,
          isValid,
          pinOk: pinCheck.ok,
          gridW,
          gridH,
          area,
          tightBBoxArea,
          routedLength,
          bends,
          areaOk,
          boxOk,
          timeOk,
          reasons,
          penalties: `ov=${cur.overlap ?? 0} oob=${cur.outOfBounds ?? 0} unr=${cur.unrouted ?? 0} pwr=${cur.powerPenalty ?? 0} io=${cur.ioLinePenalty ?? 0}`,
        });
      }

      const validRuns = trialRuns.filter((r) => r.ok);
      const validTrials = validRuns.filter((r) => r.isValid);
      const validCount = validTrials.length;
      const requiredValid = resolveMinValidTrials(thresholds.minValidTrials, trialRuns.length);
      const validOk = validCount >= requiredValid;
      const allPinsOk = validRuns.every((r) => r.pinOk);
      const checkedBoxRuns =
        requiredValid === trialRuns.length
          ? trialRuns
          : validTrials.length > 0
            ? validTrials
            : validRuns;
      const allBoxesOk = checkedBoxRuns.every((r) => r.boxOk);
      const allTimesOk = trialRuns.every((r) => r.timeOk);

      const sortedByArea = [...validRuns].sort((a, b) => a.area - b.area);
      const sortedCheckedByArea = [...checkedBoxRuns].sort((a, b) => a.area - b.area);
      const medianRun =
        sortedByArea.length > 0 ? sortedByArea[Math.floor(sortedByArea.length / 2)] : null;
      const medianArea =
        validRuns.length > 0 ? computeMedian(validRuns.map((r) => r.area)) : Infinity;
      const worstArea =
        sortedCheckedByArea.length > 0
          ? sortedCheckedByArea[sortedCheckedByArea.length - 1].area
          : Infinity;
      const medianElapsedMs = computeMedian(trialRuns.map((r) => r.elapsedMs));
      const maxElapsedMs = Math.max(...trialRuns.map((r) => r.elapsedMs));
      const medianAreaOk =
        thresholds.maxMedianArea === undefined || medianArea <= thresholds.maxMedianArea;
      const medianTimeOk =
        thresholds.maxMedianTimeMs === undefined || medianElapsedMs <= thresholds.maxMedianTimeMs;

      const passed =
        validRuns.length === trialRuns.length &&
        validOk &&
        allPinsOk &&
        allBoxesOk &&
        allTimesOk &&
        medianTimeOk &&
        medianAreaOk;
      if (!passed && required) hardFailures++;

      const reasons = [];
      for (let i = 0; i < trialRuns.length; i++) {
        if (trialRuns[i].reasons.length > 0) {
          reasons.push(trials > 1 ? `t${i + 1}:${trialRuns[i].reasons.join(',')}` : trialRuns[i].reasons.join('; '));
        }
      }
      if (!medianTimeOk) {
        reasons.push(`medTime ${medianElapsedMs}ms > ${thresholds.maxMedianTimeMs}ms`);
      }
      if (!medianAreaOk && Number.isFinite(medianArea)) {
        reasons.push(`medArea ${medianArea} > ${thresholds.maxMedianArea}`);
      }

      if (!timingByCase.has(tc.name)) timingByCase.set(tc.name, {});
      timingByCase.get(tc.name)[modeLabel] = {
        elapsedMs: medianElapsedMs,
        area: medianArea,
        isValid: validOk,
      };

      const statusText = passed
        ? required
          ? 'PASS'
          : 'PASS (diag)'
        : required
          ? `FAIL: ${reasons.join('; ')}`
          : `DIAG: ${reasons.join('; ')}`;
      const areaSummary =
        trials > 1
          ? `med ${medianArea}, worst ${worstArea} (areas [${validRuns.map((r) => r.area).join(',')}])`
          : `${medianRun ? `${medianRun.gridW}x${medianRun.gridH}` : 'N/A'} (area ${medianArea})`;
      console.log(
        `  [${statusText}] ${tc.name} (${modeLabel}, ${trials}x): med ${medianElapsedMs}ms / max ${maxElapsedMs}ms, ${areaSummary}`,
      );

      const medAreaCol =
        thresholds.maxMedianArea !== undefined
          ? `${Number.isFinite(medianArea) ? medianArea : 'N/A'} <= ${thresholds.maxMedianArea}`
          : `${Number.isFinite(medianArea) ? medianArea : 'N/A'}`;
      const elapsedCol =
        trials > 1
          ? `${medianElapsedMs}m/${maxElapsedMs}x (${thresholds.timeLimitMs}ms)`
          : `${maxElapsedMs}/${thresholds.timeLimitMs}ms`;

      rows.push({
        name: tc.name,
        size: `${tc.layout.nodes.length}n/${tc.layout.nets.length}e`,
        mode: modeLabel,
        trials: `${validCount}/${trials}`,
        elapsedMs: elapsedCol,
        valid: validOk ? 'PASS' : 'FAIL',
        medBox: medianRun ? `${medianRun.gridW}x${medianRun.gridH}` : 'N/A',
        medArea: medAreaCol,
        worstArea: `${Number.isFinite(worstArea) ? worstArea : 'N/A'} <= ${thresholds.maxArea}`,
        status: statusText,
      });

      const validAreas = validRuns.map((r) => r.area);
      const allElapsed = trialRuns.map((r) => r.elapsedMs);
      jsonResults.push({
        name: tc.name,
        required,
        nodes: tc.layout.nodes.length,
        nets: tc.layout.nets.length,
        mode: modeLabel,
        trials,
        validCount,
        validTrialRate: trials > 0 ? validCount / trials : 0,
        passed,
        seeds: trialRuns.map((r) => r.seed),
        p50TimeMs: computePercentile(allElapsed, 50),
        p95TimeMs: computePercentile(allElapsed, 95),
        p50Area: validAreas.length > 0 ? computePercentile(validAreas, 50) : null,
        p95Area: validAreas.length > 0 ? computePercentile(validAreas, 95) : null,
        worstArea: Number.isFinite(worstArea) ? worstArea : null,
        p50TightBBoxArea: validRuns.length > 0 ? computePercentile(validRuns.map((r) => r.tightBBoxArea), 50) : null,
        p50RoutedLength: validRuns.length > 0 ? computePercentile(validRuns.map((r) => r.routedLength), 50) : null,
        p50Bends: validRuns.length > 0 ? computePercentile(validRuns.map((r) => r.bends), 50) : null,
        trialRuns: trialRuns.map((r) => ({
          seed: r.seed,
          ok: r.ok,
          isValid: r.isValid,
          elapsedMs: r.elapsedMs,
          gridW: r.gridW,
          gridH: r.gridH,
          area: Number.isFinite(r.area) ? r.area : null,
          tightBBoxArea: Number.isFinite(r.tightBBoxArea) ? r.tightBBoxArea : null,
          routedLength: r.routedLength,
          bends: r.bends,
          reasons: r.reasons,
        })),
      });
    }
  }

  console.log('\n=== Endfield Native CLI Large-Scale & MT-SA Benchmark Report ===');
  console.table(rows);

  const summaryLines = [];
  for (const [name, modes] of timingByCase.entries()) {
    const st = modes.ST;
    for (const [label, mt] of Object.entries(modes)) {
      if (label === 'ST' || !st || !Number.isFinite(mt.elapsedMs) || mt.elapsedMs <= 0) continue;
      const speedup = (st.elapsedMs / mt.elapsedMs).toFixed(2);
      const areaDeltaPct =
        Number.isFinite(st.area) && Number.isFinite(mt.area) && st.area > 0
          ? (((mt.area - st.area) / st.area) * 100).toFixed(1)
          : '0.0';
      const areaDeltaLabel = Number(areaDeltaPct) > 0 ? `+${areaDeltaPct}%` : `${areaDeltaPct}%`;
      summaryLines.push(
        `  ${name}: ST=${st.elapsedMs}ms (medArea=${st.area}) vs ${label}=${mt.elapsedMs}ms (medArea=${mt.area}, ${areaDeltaLabel}) -> ${speedup}x wall-clock`,
      );
    }
  }
  if (summaryLines.length > 0) {
    console.log('\nST vs MT-SA comparison (median across trials):');
    for (const line of summaryLines) console.log(line);
  }

  if (benchmarkJsonPath) {
    let commit = 'unknown';
    try {
      commit = execFileSync('git', ['rev-parse', '--short', 'HEAD'], { cwd: repoRoot, encoding: 'utf8' }).trim();
    } catch {
      // ignore
    }
    fs.mkdirSync(path.dirname(benchmarkJsonPath), { recursive: true });
    fs.writeFileSync(
      benchmarkJsonPath,
      JSON.stringify(
        {
          commit,
          timestamp: new Date().toISOString(),
          suite: path.relative(repoRoot, suitePath),
          host: { cpus: hostCpus, totalMemBytes: os.totalmem() },
          results: jsonResults,
        },
        null,
        2,
      ) + '\n',
      'utf8',
    );
    console.log(`\nWrote benchmark JSON to ${benchmarkJsonPath}`);
  }

  if (hardFailures > 0) {
    console.error(`\nScale benchmark FAILED: ${hardFailures} required run(s) failed.`);
    process.exit(1);
  }
  console.log('\nScale benchmark PASSED: all required large-scale runs succeeded.');
}

main();
