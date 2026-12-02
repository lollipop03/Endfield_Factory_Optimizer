import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { execFileSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const repoRoot = path.resolve(__dirname, '../..');

function parseArgs(argv) {
  let suitePath = path.join(__dirname, 'scale-cases.json');
  let cliPath = path.join(repoRoot, 'build/headless/Endfield_Factory_Optimizer');
  let caseFilter = null;
  let threadsOverride = null;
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
    } else if (argv[i] === '--required-only') {
      requiredOnly = true;
    }
  }
  return { suitePath, cliPath, caseFilter, threadsOverride, requiredOnly };
}

function checkValleyIOLongSide(result) {
  const isWolong = result.ioLines?.region === 'wolong';
  const northLen = result.ioLines?.lengths?.[1] ?? 0;
  const westLen = result.ioLines?.lengths?.[3] ?? 0;
  if (isWolong || (northLen <= 0 && westLen <= 0)) return true;

  for (const n of result.nodes ?? []) {
    if (n.typeId !== 'ITEM_PORT_LOADER_1' && n.typeId !== 'ITEM_PORT_UNLOADER_1') continue;
    const w = n.rotation === 90 || n.rotation === 270 ? n.baseH : n.baseW;
    const h = n.rotation === 90 || n.rotation === 270 ? n.baseW : n.baseH;
    const onNorth = northLen > 0 && n.y === 0 && w >= h && n.x >= 0 && n.x + w <= northLen;
    const onWest = westLen > 0 && n.x === 0 && h >= w && n.y >= 0 && n.y + h <= westLen;
    if (!onNorth && !onWest) return false;
  }
  return true;
}

function runCliCase(cliPath, tc, threads) {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), `efo-scale-${tc.name}-t${threads}-`));
  const inFile = path.join(tmpDir, 'input.json');
  const outFile = path.join(tmpDir, 'output.json');

  try {
    fs.writeFileSync(inFile, JSON.stringify(tc.layout), 'utf8');

    const cliArgs = [
      '--headless',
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

    const startMs = performance.now();
    execFileSync(cliPath, cliArgs, {
      cwd: repoRoot,
      stdio: 'pipe',
      timeout: tc.timeLimitMs + 10000,
    });
    const elapsedMs = Math.round(performance.now() - startMs);
    const result = JSON.parse(fs.readFileSync(outFile, 'utf8'));
    return { ok: true, elapsedMs, result };
  } catch (err) {
    return {
      ok: false,
      elapsedMs: tc.timeLimitMs,
      error: err instanceof Error ? err.message : String(err),
    };
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
}

function main() {
  const { suitePath, cliPath, caseFilter, threadsOverride, requiredOnly } = parseArgs(process.argv.slice(2));
  if (!fs.existsSync(cliPath)) {
    console.error(`Native CLI binary not found at: ${cliPath}`);
    console.error('Build it first with: npm run build:cli');
    process.exit(1);
  }

  const suite = JSON.parse(fs.readFileSync(suitePath, 'utf8'));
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
  const timingByCase = new Map();
  let hardFailures = 0;

  for (const tc of selectedCases) {
    const threadModes = threadsOverride ?? tc.threadModes ?? [0, 4];
    const required = tc.required !== false;

    for (const threads of threadModes) {
      const modeLabel = threads > 0 ? `MT-${threads}` : 'ST';
      const run = runCliCase(cliPath, tc, threads);

      if (!run.ok) {
        if (required) hardFailures++;
        console.log(`  [${required ? 'FAIL' : 'DIAG'}] ${tc.name} (${modeLabel}): exec failed (${run.error})`);
        rows.push({
          name: tc.name,
          size: `${tc.layout.nodes.length}n/${tc.layout.nets.length}e`,
          mode: modeLabel,
          elapsedMs: `ERR/${tc.timeLimitMs}ms`,
          valid: 'FAIL',
          box: 'N/A',
          area: `N/A <= ${tc.benchmark.maxArea}`,
          penalties: run.error,
          status: required ? 'FAIL (exec)' : 'DIAG (exec)',
        });
        continue;
      }

      const cur = run.result.optimizerState?.currentState ?? {};
      const routes = run.result.optimizerState?.currentRouting ?? [];
      const allRoutesOk = routes.length === tc.layout.nets.length && routes.every((r) => r.success);
      const ioLongSideOk = checkValleyIOLongSide(run.result);
      const isValid = Boolean(cur.isValid) && allRoutesOk && ioLongSideOk;

      const gridW = cur.gridWidth ?? 0;
      const gridH = cur.gridHeight ?? 0;
      const area = gridW * gridH;
      const areaOk = area > 0 && area <= tc.benchmark.maxArea;
      const timeOk = run.elapsedMs <= tc.timeLimitMs;
      const passed = isValid && areaOk && timeOk;

      if (!passed && required) hardFailures++;

      const reasons = [];
      if (!isValid) {
        reasons.push(
          `invalid(ov=${cur.overlap ?? '?'},oob=${cur.outOfBounds ?? '?'},unr=${cur.unrouted ?? '?'},pwr=${cur.powerPenalty ?? '?'},io=${cur.ioLinePenalty ?? '?'})`,
        );
      }
      if (!areaOk) reasons.push(`area ${area} > ${tc.benchmark.maxArea}`);
      if (!timeOk) reasons.push(`time ${run.elapsedMs}ms > ${tc.timeLimitMs}ms`);

      if (!timingByCase.has(tc.name)) timingByCase.set(tc.name, {});
      timingByCase.get(tc.name)[modeLabel] = { elapsedMs: run.elapsedMs, area, isValid };

      const statusText = passed
        ? required
          ? 'PASS'
          : 'PASS (diag)'
        : required
          ? `FAIL: ${reasons.join('; ')}`
          : `DIAG: ${reasons.join('; ')}`;
      console.log(`  [${statusText}] ${tc.name} (${modeLabel}): ${run.elapsedMs}ms, ${gridW}x${gridH} (area ${area})`);

      rows.push({
        name: tc.name,
        size: `${tc.layout.nodes.length}n/${tc.layout.nets.length}e`,
        mode: modeLabel,
        elapsedMs: `${run.elapsedMs}/${tc.timeLimitMs}ms`,
        valid: isValid ? 'PASS' : 'FAIL',
        box: `${gridW}x${gridH}`,
        area: `${area} <= ${tc.benchmark.maxArea}`,
        penalties: `ov=${cur.overlap ?? 0} oob=${cur.outOfBounds ?? 0} unr=${cur.unrouted ?? 0} pwr=${cur.powerPenalty ?? 0} io=${cur.ioLinePenalty ?? 0}`,
        status: statusText,
      });
    }
  }

  console.log('\n=== Endfield Native CLI Large-Scale & MT-SA Benchmark Report ===');
  console.table(rows);

  const summaryLines = [];
  for (const [name, modes] of timingByCase.entries()) {
    const st = modes.ST;
    for (const [label, mt] of Object.entries(modes)) {
      if (label === 'ST' || !st || mt.elapsedMs <= 0) continue;
      const speedup = (st.elapsedMs / mt.elapsedMs).toFixed(2);
      const areaDeltaPct = st.area > 0 ? (((mt.area - st.area) / st.area) * 100).toFixed(1) : '0.0';
      const areaDeltaLabel = Number(areaDeltaPct) > 0 ? `+${areaDeltaPct}%` : `${areaDeltaPct}%`;
      summaryLines.push(
        `  ${name}: ST=${st.elapsedMs}ms (area=${st.area}) vs ${label}=${mt.elapsedMs}ms (area=${mt.area}, ${areaDeltaLabel}) -> ${speedup}x wall-clock`,
      );
    }
  }
  if (summaryLines.length > 0) {
    console.log('\nST vs MT-SA comparison:');
    for (const line of summaryLines) console.log(line);
  }

  if (hardFailures > 0) {
    console.error(`\nScale benchmark FAILED: ${hardFailures} required run(s) failed.`);
    process.exit(1);
  }
  console.log('\nScale benchmark PASSED: all required large-scale runs succeeded.');
}

main();
