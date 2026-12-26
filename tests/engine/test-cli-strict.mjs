import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const repoRoot = path.resolve(__dirname, '../..');
const cliPath = process.argv[2]
  ? path.resolve(process.argv[2])
  : path.join(repoRoot, 'build/headless/Endfield_Factory_Optimizer');

if (!fs.existsSync(cliPath)) {
  console.error(`CLI binary not found: ${cliPath}`);
  process.exit(1);
}

const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'efo-cli-strict-'));
try {
  // Invalid layout: two overlapping unpowered furnaces with zero pylons and 0 iterations.
  const invalidLayout = {
    nodes: [
      { id: 0, typeId: 'ITEM_PORT_FURNANCE_1', baseW: 3, baseH: 3, x: 2, y: 2, rotation: 0, recipeId: 'FURNANCE_IRON_NUGGET_1' },
      { id: 1, typeId: 'ITEM_PORT_FURNANCE_1', baseW: 3, baseH: 3, x: 2, y: 2, rotation: 0, recipeId: 'FURNANCE_IRON_NUGGET_1' },
    ],
    nets: [],
    ioLines: { enabled: true, region: 'valley_iv', lengths: [0, 10, 0, 10, 0, 0, 0, 0, 0] },
  };
  const invalidIn = path.join(tmpDir, 'invalid.json');
  const strictOut = path.join(tmpDir, 'strict_out.json');
  const allowOut = path.join(tmpDir, 'allow_out.json');
  fs.writeFileSync(invalidIn, JSON.stringify(invalidLayout), 'utf8');

  // 1) Default (no strict flag) must exit 2 and refuse to write output file.
  let defaultExit = 0;
  try {
    execFileSync(
      cliPath,
      ['--headless', '--input', invalidIn, '--output', strictOut, '--width', '12', '--height', '12', '--iterations', '10', '--no-auto-shrink', '--disable-lp'],
      { cwd: repoRoot, stdio: 'pipe', timeout: 15000 },
    );
  } catch (err) {
    defaultExit = err?.status ?? -1;
  }
  assert.equal(defaultExit, 2, `expected exit 2 by default, got ${defaultExit}`);
  assert.equal(fs.existsSync(strictOut), false, 'default strict mode must not write invalid output file');

  // 1b) Explicit --strict alias must also exit 2 and refuse to write output file.
  let strictExit = 0;
  try {
    execFileSync(
      cliPath,
      ['--headless', '--strict', '--input', invalidIn, '--output', strictOut, '--width', '12', '--height', '12', '--iterations', '10', '--no-auto-shrink', '--disable-lp'],
      { cwd: repoRoot, stdio: 'pipe', timeout: 15000 },
    );
  } catch (err) {
    strictExit = err?.status ?? -1;
  }
  assert.equal(strictExit, 2, `expected exit 2 under --strict, got ${strictExit}`);
  assert.equal(fs.existsSync(strictOut), false, '--strict must not write invalid output file');

  // 2) --allow-invalid must exit 0 and write output file.
  execFileSync(
    cliPath,
    ['--headless', '--allow-invalid', '--input', invalidIn, '--output', allowOut, '--width', '12', '--height', '12', '--iterations', '10', '--no-auto-shrink', '--disable-lp'],
    { cwd: repoRoot, stdio: 'pipe', timeout: 15000 },
  );
  assert.equal(fs.existsSync(allowOut), true, '--allow-invalid must write output file');

  // 2b) Last-flag-wins precedence: --allow-invalid --strict exits 2; --strict --allow-invalid exits 0.
  const allowThenStrictOut = path.join(tmpDir, 'allow_then_strict.json');
  let allowThenStrictExit = 0;
  try {
    execFileSync(
      cliPath,
      ['--headless', '--allow-invalid', '--strict', '--input', invalidIn, '--output', allowThenStrictOut, '--width', '12', '--height', '12', '--iterations', '10', '--no-auto-shrink', '--disable-lp'],
      { cwd: repoRoot, stdio: 'pipe', timeout: 15000 },
    );
  } catch (err) {
    allowThenStrictExit = err?.status ?? -1;
  }
  assert.equal(allowThenStrictExit, 2, `expected exit 2 for --allow-invalid --strict, got ${allowThenStrictExit}`);
  assert.equal(fs.existsSync(allowThenStrictOut), false, '--allow-invalid --strict must not write invalid output file');

  const strictThenAllowOut = path.join(tmpDir, 'strict_then_allow.json');
  execFileSync(
    cliPath,
    ['--headless', '--strict', '--allow-invalid', '--input', invalidIn, '--output', strictThenAllowOut, '--width', '12', '--height', '12', '--iterations', '10', '--no-auto-shrink', '--disable-lp'],
    { cwd: repoRoot, stdio: 'pipe', timeout: 15000 },
  );
  assert.equal(fs.existsSync(strictThenAllowOut), true, '--strict --allow-invalid must write output file');

  // 3) Valid layout with default strict and --seed 12345 twice must exit 0 and match byte-identically.
  const validLayout = {
    nodes: [
      { id: 0, typeId: 'ITEM_PORT_POWER_DIFFUSER_1', baseW: 2, baseH: 2, x: 2, y: 2, rotation: 0, recipeId: '' },
      { id: 1, typeId: 'ITEM_PORT_FURNANCE_1', baseW: 3, baseH: 3, x: 5, y: 2, rotation: 0, recipeId: 'FURNANCE_IRON_NUGGET_1' },
    ],
    nets: [],
    ioLines: { enabled: true, region: 'valley_iv', lengths: [0, 10, 0, 10, 0, 0, 0, 0, 0] },
  };
  const validIn = path.join(tmpDir, 'valid.json');
  const detOut1 = path.join(tmpDir, 'det1.json');
  const detOut2 = path.join(tmpDir, 'det2.json');
  fs.writeFileSync(validIn, JSON.stringify(validLayout), 'utf8');

  const detArgs = (outFile) => [
    '--headless', '--seed', '12345',
    '--input', validIn, '--output', outFile,
    '--width', '12', '--height', '12', '--iterations', '50',
  ];
  execFileSync(cliPath, detArgs(detOut1), { cwd: repoRoot, stdio: 'pipe', timeout: 15000 });
  execFileSync(cliPath, detArgs(detOut2), { cwd: repoRoot, stdio: 'pipe', timeout: 15000 });
  assert.equal(
    fs.readFileSync(detOut1, 'utf8'),
    fs.readFileSync(detOut2, 'utf8'),
    'seeded ST default-strict runs must produce byte-identical output',
  );

  console.log('[OK] CLI default --strict / alias / --allow-invalid / precedence / ST --seed determinism checks passed');
} finally {
  fs.rmSync(tmpDir, { recursive: true, force: true });
}
