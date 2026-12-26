#!/usr/bin/env node
/**
 * Optional local loopback-only HTTP refine server wrapping Endfield_Factory_Optimizer --headless.
 * Matches web/src/engine/remoteRefine.ts (POST /refine { layoutJson, budgetMs?, seed?, options? }).
 * Zero external dependencies (Node built-ins only).
 */
import http from 'node:http';
import fs from 'node:fs/promises';
import os from 'node:os';
import path from 'node:path';
import { execFile } from 'node:child_process';
import { fileURLToPath, pathToFileURL } from 'node:url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const DEFAULT_REPO_ROOT = path.resolve(__dirname, '..');
const DEFAULT_BINARY = path.join(DEFAULT_REPO_ROOT, 'build/headless/Endfield_Factory_Optimizer');
const DEFAULT_PORT = 8787;
const DEFAULT_BUDGET_MS = 30_000;
const UNLIMITED_BUDGET_CAP_MS = 105_000;
const MAX_BUDGET_MS = 300_000;
const MAX_BODY_BYTES = 8 * 1024 * 1024;
const MAX_TIMEOUT_MS = 330_000;
const LOOPBACK_HOSTS = new Set(['127.0.0.1', 'localhost', '[::1]', '::1']);

function clamp(val, min, max) {
  return Math.min(max, Math.max(min, val));
}

function isAllowedHost(hostHeader) {
  if (typeof hostHeader !== 'string' || !hostHeader.trim()) return false;
  try {
    const parsed = new URL(`http://${hostHeader.trim()}`);
    if (
      parsed.username !== '' ||
      parsed.password !== '' ||
      parsed.pathname !== '/' ||
      parsed.search !== '' ||
      parsed.hash !== ''
    ) {
      return false;
    }
    return LOOPBACK_HOSTS.has(parsed.hostname.toLowerCase());
  } catch {
    return false;
  }
}

function isAllowedOrigin(origin, extraOrigins) {
  if (!origin) return true;
  if (extraOrigins.has(origin)) return true;
  try {
    const parsed = new URL(origin);
    if (parsed.protocol !== 'http:' && parsed.protocol !== 'https:') return false;
    return LOOPBACK_HOSTS.has(parsed.hostname.toLowerCase());
  } catch {
    return false;
  }
}

export function resolveEffectiveBudgetMs(body) {
  if (body?.budgetMs === undefined) return DEFAULT_BUDGET_MS;
  if (typeof body.budgetMs !== 'number' || !Number.isFinite(body.budgetMs)) {
    return DEFAULT_BUDGET_MS;
  }
  return clamp(Math.floor(body.budgetMs), 0, MAX_BUDGET_MS);
}

/**
 * Sanitizes and maps an allowlisted request payload to headless CLI flags.
 * Never accepts caller-supplied binaries, filesystem paths, or raw arguments.
 */
export function buildCliArgs(body, inFile, outFile) {
  const args = ['--headless', '--allow-invalid', '--input', inFile, '--output', outFile];

  const budgetMs = resolveEffectiveBudgetMs(body);
  const cliBudgetMs = budgetMs > 0 ? budgetMs : UNLIMITED_BUDGET_CAP_MS;
  args.push('--budget-ms', String(cliBudgetMs));

  if (
    typeof body?.seed === 'number' &&
    Number.isInteger(body.seed) &&
    body.seed >= 0 &&
    body.seed <= 2_147_483_647
  ) {
    args.push('--seed', String(body.seed));
  }

  const opts = body?.options;
  if (opts && typeof opts === 'object' && !Array.isArray(opts)) {
    if (typeof opts.initialTemp === 'number' && Number.isFinite(opts.initialTemp)) {
      args.push('--temp', String(clamp(opts.initialTemp, 1, 100)));
    }
    if (typeof opts.coolingRate === 'number' && Number.isFinite(opts.coolingRate)) {
      args.push('--cooling', String(clamp(opts.coolingRate, 0.999, 0.99999)));
    }
    if (
      typeof opts.maxIterations === 'number' &&
      Number.isFinite(opts.maxIterations) &&
      Math.floor(opts.maxIterations) > 0
    ) {
      args.push('--iterations', String(clamp(Math.floor(opts.maxIterations), 100, 1_000_000)));
    }
    if (typeof opts.autoShrink === 'boolean') {
      args.push(opts.autoShrink ? '--auto-shrink' : '--no-auto-shrink');
    }
    if (typeof opts.enableLP === 'boolean') {
      args.push(opts.enableLP ? '--enable-lp' : '--disable-lp');
    }
    if (typeof opts.enableDynamicPorts === 'boolean') {
      args.push(opts.enableDynamicPorts ? '--enable-dynamic-ports' : '--disable-dynamic-ports');
    }
    if (typeof opts.autoManagePylons === 'boolean') {
      args.push(opts.autoManagePylons ? '--auto-pylons' : '--no-auto-pylons');
    }
  }

  return args;
}

function sendJson(res, status, payload, corsHeaders = {}) {
  if (res.writableEnded || res.destroyed) return;
  const text = JSON.stringify(payload);
  res.writeHead(status, {
    'Content-Type': 'application/json; charset=utf-8',
    'Content-Length': Buffer.byteLength(text),
    ...corsHeaders,
  });
  res.end(text);
}

function readBodyLimited(req, maxBytes) {
  return new Promise((resolve, reject) => {
    const cl = req.headers['content-length'];
    if (cl !== undefined) {
      const len = Number(cl);
      if (!Number.isFinite(len) || len < 0) {
        reject(Object.assign(new Error('Invalid Content-Length'), { statusCode: 400 }));
        req.resume();
        return;
      }
      if (len > maxBytes) {
        reject(Object.assign(new Error('Request body too large'), { statusCode: 413 }));
        req.resume();
        return;
      }
    }

    const chunks = [];
    let total = 0;
    let settled = false;
    req.on('data', (chunk) => {
      if (settled) return;
      total += chunk.length;
      if (total > maxBytes) {
        settled = true;
        reject(Object.assign(new Error('Request body too large'), { statusCode: 413 }));
        req.resume();
        return;
      }
      chunks.push(chunk);
    });
    req.on('end', () => {
      if (settled) return;
      settled = true;
      resolve(Buffer.concat(chunks).toString('utf8'));
    });
    req.on('error', (err) => {
      if (settled) return;
      settled = true;
      reject(err);
    });
    const onAbort = () => {
      if (settled || req.complete) return;
      settled = true;
      reject(Object.assign(new Error('Request aborted'), { statusCode: 400 }));
    };
    req.on('aborted', onAbort);
    req.on('close', onAbort);
  });
}

function defaultRunCli(binary, args, { cwd, timeout, onChild }) {
  return new Promise((resolve, reject) => {
    const child = execFile(
      binary,
      args,
      { cwd, shell: false, timeout, killSignal: 'SIGKILL', maxBuffer: MAX_BODY_BYTES },
      (err, stdout, stderr) => {
        onChild(null);
        if (err) {
          reject(Object.assign(err, { stdout, stderr }));
        } else {
          resolve({ stdout, stderr });
        }
      },
    );
    onChild(child);
  });
}

export function createRefineServer(config = {}) {
  const binary = config.binary ?? DEFAULT_BINARY;
  const repoRoot = config.repoRoot ?? DEFAULT_REPO_ROOT;
  const maxBodyBytes = config.maxBodyBytes ?? MAX_BODY_BYTES;
  const extraOrigins = new Set(config.allowOrigins ?? []);
  const runCli = config.runCli ?? defaultRunCli;

  let busy = false;
  let activeChild = null;

  const server = http.createServer(async (req, res) => {
    if (!isAllowedHost(req.headers.host)) {
      sendJson(res, 403, { error: 'Forbidden host header' });
      return;
    }

    const origin = req.headers.origin;
    if (!isAllowedOrigin(origin, extraOrigins)) {
      sendJson(res, 403, { error: 'Origin not allowed' });
      return;
    }

    const allowPrivateNetwork =
      req.method === 'OPTIONS' &&
      String(req.headers['access-control-request-private-network'] ?? '').toLowerCase() === 'true';
    const corsHeaders = origin
      ? {
          'Access-Control-Allow-Origin': origin,
          Vary: 'Origin',
          'Access-Control-Allow-Methods': 'POST, OPTIONS',
          'Access-Control-Allow-Headers': 'Content-Type',
          ...(allowPrivateNetwork ? { 'Access-Control-Allow-Private-Network': 'true' } : {}),
        }
      : {};

    const urlPath = (req.url ?? '').split('?')[0];
    if (urlPath !== '/refine') {
      sendJson(res, 404, { error: 'Not found' }, corsHeaders);
      return;
    }

    if (req.method === 'OPTIONS') {
      res.writeHead(204, corsHeaders);
      res.end();
      return;
    }

    if (req.method !== 'POST') {
      sendJson(res, 405, { error: 'Method not allowed' }, corsHeaders);
      return;
    }

    const contentType = String(req.headers['content-type'] ?? '').toLowerCase();
    if (!contentType.startsWith('application/json')) {
      sendJson(res, 415, { error: 'Content-Type must be application/json' }, corsHeaders);
      return;
    }

    if (busy) {
      res.setHeader('Retry-After', '2');
      sendJson(res, 429, { error: 'Refine server is busy' }, corsHeaders);
      return;
    }

    let raw;
    try {
      raw = await readBodyLimited(req, maxBodyBytes);
    } catch (err) {
      const code = err?.statusCode ?? 400;
      sendJson(res, code, { error: err?.message ?? 'Invalid request body' }, corsHeaders);
      return;
    }

    let body;
    try {
      body = JSON.parse(raw);
    } catch {
      sendJson(res, 400, { error: 'Invalid JSON body' }, corsHeaders);
      return;
    }

    if (!body || typeof body !== 'object' || Array.isArray(body)) {
      sendJson(res, 400, { error: 'Request body must be a JSON object' }, corsHeaders);
      return;
    }
    if (typeof body.layoutJson !== 'string' || body.layoutJson.length === 0) {
      sendJson(res, 400, { error: 'layoutJson must be a non-empty string' }, corsHeaders);
      return;
    }

    let parsedLayout;
    try {
      parsedLayout = JSON.parse(body.layoutJson);
    } catch {
      sendJson(res, 400, { error: 'layoutJson must contain valid JSON' }, corsHeaders);
      return;
    }
    if (!parsedLayout || typeof parsedLayout !== 'object' || Array.isArray(parsedLayout)) {
      sendJson(res, 400, { error: 'layoutJson must encode a JSON object' }, corsHeaders);
      return;
    }

    if (busy) {
      res.setHeader('Retry-After', '2');
      sendJson(res, 429, { error: 'Refine server is busy' }, corsHeaders);
      return;
    }

    busy = true;
    let tmpDir = null;
    let responseStatus = 502;
    let responsePayload = { error: 'Optimizer failed' };
    try {
      tmpDir = await fs.mkdtemp(path.join(os.tmpdir(), 'efo-refine-'));
      const inFile = path.join(tmpDir, 'input.json');
      const outFile = path.join(tmpDir, 'output.json');
      await fs.writeFile(inFile, body.layoutJson, { encoding: 'utf8', mode: 0o600 });

      const args = buildCliArgs(body, inFile, outFile);
      const budgetMs = resolveEffectiveBudgetMs(body);
      const timeout =
        budgetMs > 0
          ? Math.min(MAX_TIMEOUT_MS, budgetMs + 15_000)
          : UNLIMITED_BUDGET_CAP_MS + 15_000;

      await runCli(binary, args, {
        cwd: repoRoot,
        timeout,
        onChild: (child) => {
          activeChild = child;
        },
      });

      const outJson = await fs.readFile(outFile, 'utf8');
      if (!outJson) {
        responseStatus = 502;
        responsePayload = { error: 'Optimizer produced empty output' };
      } else {
        responseStatus = 200;
        responsePayload = { layoutJson: outJson };
      }
    } catch (err) {
      if (err?.killed && err?.signal === 'SIGKILL') {
        responseStatus = 504;
        responsePayload = { error: 'Optimizer timed out' };
      } else {
        const stderrTail = typeof err?.stderr === 'string' ? err.stderr.trim().slice(-240) : '';
        responseStatus = 502;
        responsePayload = {
          error: stderrTail ? `Optimizer failed: ${stderrTail}` : 'Optimizer failed',
        };
      }
    } finally {
      activeChild = null;
      busy = false;
      if (tmpDir) {
        await fs.rm(tmpDir, { recursive: true, force: true }).catch(() => {});
      }
    }
    sendJson(res, responseStatus, responsePayload, corsHeaders);
  });

  server.requestTimeout = MAX_TIMEOUT_MS + 10_000;
  server.headersTimeout = 15_000;

  return {
    server,
    killActiveChild() {
      if (activeChild && !activeChild.killed) {
        activeChild.kill('SIGKILL');
      }
    },
  };
}

function parseCliFlags(argv) {
  let port = Number.parseInt(process.env.PORT ?? String(DEFAULT_PORT), 10);
  let binary = process.env.REFINE_BIN ?? DEFAULT_BINARY;
  const allowOrigins = [];

  for (let i = 0; i < argv.length; i++) {
    if (argv[i] === '--port' && argv[i + 1]) {
      port = Number.parseInt(argv[++i], 10);
    } else if (argv[i] === '--binary' && argv[i + 1]) {
      binary = path.resolve(argv[++i]);
    } else if (argv[i] === '--allow-origin' && argv[i + 1]) {
      allowOrigins.push(argv[++i]);
    }
  }
  if (!Number.isInteger(port) || port < 0 || port > 65535) {
    throw new Error(`Invalid port: ${port}`);
  }
  return { port, binary, allowOrigins };
}

const isMain =
  Boolean(process.argv[1]) &&
  import.meta.url === pathToFileURL(path.resolve(process.argv[1])).href;

if (isMain) {
  const { port, binary, allowOrigins } = parseCliFlags(process.argv.slice(2));
  const { server, killActiveChild } = createRefineServer({ binary, allowOrigins });

  const shutdown = () => {
    killActiveChild();
    server.close(() => process.exit(0));
    setTimeout(() => process.exit(0), 5000).unref();
  };
  process.on('SIGINT', shutdown);
  process.on('SIGTERM', shutdown);

  server.listen(port, '127.0.0.1', () => {
    const addr = server.address();
    const actualPort = typeof addr === 'object' && addr ? addr.port : port;
    console.log(`Refine server listening on http://127.0.0.1:${actualPort}/refine (binary: ${binary})`);
  });
}
