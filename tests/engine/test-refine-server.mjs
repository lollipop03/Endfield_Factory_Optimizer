import assert from 'node:assert/strict';
import fs from 'node:fs';
import fsPromises from 'node:fs/promises';
import http from 'node:http';
import path from 'node:path';
import { describe, it } from 'node:test';
import { buildCliArgs, createRefineServer } from '../../scripts/refine-server.mjs';

function startServer(config = {}) {
  const instance = createRefineServer(config);
  return new Promise((resolve, reject) => {
    instance.server.on('error', reject);
    instance.server.listen(0, '127.0.0.1', () => {
      const addr = instance.server.address();
      resolve({
        port: addr.port,
        baseUrl: `http://127.0.0.1:${addr.port}`,
        close: () =>
          new Promise((res) => {
            instance.killActiveChild();
            instance.server.close(() => res());
          }),
      });
    });
  });
}

function rawRequest({ port, method = 'POST', reqPath = '/refine', headers = {}, body = '' }) {
  return new Promise((resolve, reject) => {
    const req = http.request(
      { host: '127.0.0.1', port, method, path: reqPath, headers },
      (res) => {
        const chunks = [];
        res.on('data', (c) => chunks.push(c));
        res.on('end', () => {
          resolve({
            status: res.statusCode,
            headers: res.headers,
            text: Buffer.concat(chunks).toString('utf8'),
          });
        });
      },
    );
    req.on('error', reject);
    if (body) req.write(body);
    req.end();
  });
}

describe('refine-server', () => {
  it('sanitizes and clamps CLI arguments and drops unknown option keys', () => {
    const args = buildCliArgs(
      {
        budgetMs: 999_999,
        seed: 42,
        options: {
          initialTemp: 500,
          coolingRate: 0.5,
          maxIterations: 50,
          autoShrink: true,
          enableLP: false,
          enableDynamicPorts: true,
          autoManagePylons: false,
          evilFlag: '--exec=sh',
        },
      },
      '/tmp/in.json',
      '/tmp/out.json',
    );
    assert.deepEqual(args, [
      '--headless',
      '--allow-invalid',
      '--input',
      '/tmp/in.json',
      '--output',
      '/tmp/out.json',
      '--budget-ms',
      '300000',
      '--seed',
      '42',
      '--temp',
      '100',
      '--cooling',
      '0.999',
      '--iterations',
      '100',
      '--auto-shrink',
      '--disable-lp',
      '--enable-dynamic-ports',
      '--no-auto-pylons',
    ]);

    const unlimitedArgs = buildCliArgs({ budgetMs: 0 }, '/tmp/in.json', '/tmp/out.json');
    const budgetIdx = unlimitedArgs.indexOf('--budget-ms');
    assert.notEqual(budgetIdx, -1);
    assert.equal(unlimitedArgs[budgetIdx + 1], '105000');
  });

  it('handles 200 happy path, cleans temp dir, and handles CORS preflight', async () => {
    let seenTmpDir = '';
    const srv = await startServer({
      runCli: async (_bin, args) => {
        const inIdx = args.indexOf('--input');
        const outIdx = args.indexOf('--output');
        seenTmpDir = path.dirname(args[inIdx + 1]);
        const input = await fsPromises.readFile(args[inIdx + 1], 'utf8');
        await fsPromises.writeFile(args[outIdx + 1], input);
      },
    });
    try {
      const pre = await rawRequest({
        port: srv.port,
        method: 'OPTIONS',
        headers: {
          Origin: 'http://localhost:5173',
          'Access-Control-Request-Private-Network': 'true',
        },
      });
      assert.equal(pre.status, 204);
      assert.equal(pre.headers['access-control-allow-origin'], 'http://localhost:5173');
      assert.equal(pre.headers['access-control-allow-private-network'], 'true');

      const body = JSON.stringify({ layoutJson: '{"nodes":[],"nets":[]}', seed: 7, budgetMs: 500 });
      const ok = await rawRequest({
        port: srv.port,
        headers: {
          'Content-Type': 'application/json',
          Origin: 'http://localhost:5173',
          'Content-Length': String(Buffer.byteLength(body)),
        },
        body,
      });
      assert.equal(ok.status, 200);
      assert.equal(JSON.parse(ok.text).layoutJson, '{"nodes":[],"nets":[]}');
      assert.equal(fs.existsSync(seenTmpDir), false);
    } finally {
      await srv.close();
    }
  });

  it('rejects bad Host, foreign Origin, wrong path/method/content-type, invalid JSON, and oversize body', async () => {
    const srv = await startServer({ maxBodyBytes: 128 });
    try {
      const badHost = await rawRequest({
        port: srv.port,
        headers: { Host: 'evil.example:8787' },
      });
      assert.equal(badHost.status, 403);

      const userInfoHost = await rawRequest({
        port: srv.port,
        headers: { Host: 'user@127.0.0.1:8787' },
      });
      assert.equal(userInfoHost.status, 403);

      const pathHost = await rawRequest({
        port: srv.port,
        headers: { Host: '127.0.0.1:8787/foo' },
      });
      assert.equal(pathHost.status, 403);

      const badOrigin = await rawRequest({
        port: srv.port,
        headers: { Origin: 'https://evil.example' },
      });
      assert.equal(badOrigin.status, 403);

      const wrongPath = await rawRequest({ port: srv.port, reqPath: '/nope' });
      assert.equal(wrongPath.status, 404);

      const wrongMethod = await rawRequest({ port: srv.port, method: 'GET' });
      assert.equal(wrongMethod.status, 405);

      const wrongType = await rawRequest({
        port: srv.port,
        headers: { 'Content-Type': 'text/plain' },
        body: '{}',
      });
      assert.equal(wrongType.status, 415);

      const badJson = await rawRequest({
        port: srv.port,
        headers: { 'Content-Type': 'application/json' },
        body: '{bad',
      });
      assert.equal(badJson.status, 400);

      const badLayout = await rawRequest({
        port: srv.port,
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ layoutJson: 'not-json' }),
      });
      assert.equal(badLayout.status, 400);

      const tooBig = await rawRequest({
        port: srv.port,
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ layoutJson: 'x'.repeat(256) }),
      });
      assert.equal(tooBig.status, 413);
    } finally {
      await srv.close();
    }
  });

  it('enforces single-flight 429 and cleans temp dir on CLI failure', async () => {
    let release;
    let seenTmpDir = '';
    const started = new Promise((res) => {
      release = res;
    });
    let finishFirst;
    const srv = await startServer({
      runCli: async (_bin, args) => {
        seenTmpDir = path.dirname(args[args.indexOf('--input') + 1]);
        release();
        await new Promise((_resolve, reject) => {
          finishFirst = () => reject(Object.assign(new Error('boom'), { stderr: 'fail detail' }));
        });
      },
    });
    try {
      const payload = JSON.stringify({ layoutJson: '{"nodes":[]}' });
      const first = rawRequest({
        port: srv.port,
        headers: { 'Content-Type': 'application/json' },
        body: payload,
      });
      await started;

      const second = await rawRequest({
        port: srv.port,
        headers: { 'Content-Type': 'application/json' },
        body: payload,
      });
      assert.equal(second.status, 429);
      assert.equal(second.headers['retry-after'], '2');

      finishFirst();
      const firstRes = await first;
      assert.equal(firstRes.status, 502);
      assert.match(firstRes.text, /fail detail/);
      assert.equal(fs.existsSync(seenTmpDir), false);
    } finally {
      await srv.close();
    }
  });

  it('refines a real minimal layout end-to-end when headless CLI binary exists', async (t) => {
    const localBin = path.resolve('build/headless/Endfield_Factory_Optimizer');
    const bin = fs.existsSync(localBin) ? localBin : null;
    if (!bin) {
      t.skip('headless CLI binary not built');
      return;
    }
    const preset = JSON.parse(
      fs.readFileSync(path.resolve('tests/benchmarks/preset-cases.json'), 'utf8'),
    ).cases[0];
    const layoutJson = JSON.stringify(preset.layout);
    const srv = await startServer({ binary: bin });
    try {
      const res = await rawRequest({
        port: srv.port,
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ layoutJson, budgetMs: 200, seed: 42 }),
      });
      assert.equal(res.status, 200, res.text);
      const parsed = JSON.parse(JSON.parse(res.text).layoutJson);
      assert.equal(Array.isArray(parsed.nodes), true);
      assert.equal(parsed.nodes.length, preset.layout.nodes.length);
    } finally {
      await srv.close();
    }
  });
});
