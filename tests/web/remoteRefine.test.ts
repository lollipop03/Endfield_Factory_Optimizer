import { describe, expect, it, vi } from 'vitest';
import type { SessionState } from '../../web/src/domain';
import type { OptimizerBackend } from '../../web/src/engine/backend';
import { RemoteRefineClient } from '../../web/src/engine/remoteRefine';

function makeFakeState(width: number): SessionState {
  return {
    grid: { width, height: 12 },
    ioLines: {
      enabled: false,
      region: 'valley_iv',
      lengths: [0, 0, 0, 0],
      waterSides: [false, false, false, false],
      maxBusPorts: 1,
      maxBusSections: 12,
    },
    nodes: [],
    nets: [],
    routedNets: [],
    options: {
      initialTemp: 5,
      coolingRate: 0.9995,
      autoShrink: true,
      enableLP: true,
      enableDynamicPorts: true,
      autoManagePylons: false,
      maxIterations: 0,
    },
    stats: {
      temperature: 0,
      iteration: 0,
      energy: 0,
      bestEnergy: null,
      hasBest: false,
      hasBestValid: false,
      bestValidGridW: -1,
      bestValidGridH: -1,
      gridW: width,
      gridH: 12,
      isValid: true,
      wireLen: 0,
      overlap: 0,
      oob: 0,
      unrouted: 0,
      bends: 0,
      powerPenalty: 0,
      ioLinePenalty: 0,
      isSingleThreadRunning: false,
      isParallelRunning: false,
      isOptimizing: false,
      canUndo: false,
      supportsParallel: false,
    },
  };
}

function makeMockBackend(exportJson: string, refinedState = makeFakeState(10)): OptimizerBackend {
  return {
    exportLayoutJson: vi.fn(async () => exportJson),
    loadLayoutJson: vi.fn(async () => ({ ok: true, state: refinedState })),
  } as unknown as OptimizerBackend;
}

describe('RemoteRefineClient', () => {
  it('exports checkpoint, POSTs request, and reloads refined layout', async () => {
    const refinedState = makeFakeState(9);
    const backend = makeMockBackend('{"nodes":[]}', refinedState);
    const fetchImpl = vi.fn(async (_url: string | URL | Request, init?: RequestInit) => {
      const sent = JSON.parse(String(init?.body));
      expect(sent).toEqual({ layoutJson: '{"nodes":[]}', budgetMs: 500, seed: 42 });
      return new Response(JSON.stringify({ layoutJson: '{"nodes":[{"id":1}]}' }), {
        status: 200,
        headers: { 'Content-Type': 'application/json' },
      });
    }) as typeof fetch;

    const client = new RemoteRefineClient('http://localhost:8787/refine', fetchImpl);
    const result = await client.refine(backend, { budgetMs: 500, seed: 42 });
    expect(result).toBe(refinedState);
    expect(backend.exportLayoutJson).toHaveBeenCalledTimes(1);
    expect(backend.loadLayoutJson).toHaveBeenCalledWith('{"nodes":[{"id":1}]}');
  });

  it('rejects HTTP 500 without calling loadLayoutJson', async () => {
    const backend = makeMockBackend('{"nodes":[]}');
    const fetchImpl = vi.fn(async () => new Response('boom', { status: 500 })) as typeof fetch;

    const client = new RemoteRefineClient('http://localhost:8787/refine', fetchImpl);
    await expect(client.refine(backend)).rejects.toThrow(/HTTP 500/);
    expect(backend.loadLayoutJson).not.toHaveBeenCalled();
  });

  it('rejects invalid response payload without mutating backend', async () => {
    const backend = makeMockBackend('{"nodes":[]}');
    const fetchImpl = vi.fn(
      async () => new Response(JSON.stringify({ layoutJson: '' }), { status: 200 }),
    ) as typeof fetch;

    const client = new RemoteRefineClient('http://localhost:8787/refine', fetchImpl);
    await expect(client.refine(backend)).rejects.toThrow(/invalid response payload/i);
    expect(backend.loadLayoutJson).not.toHaveBeenCalled();
  });

  it('throws before calling fetch when exportLayoutJson returns empty string', async () => {
    const backend = makeMockBackend('');
    const fetchImpl = vi.fn() as typeof fetch;

    const client = new RemoteRefineClient('http://localhost:8787/refine', fetchImpl);
    await expect(client.refine(backend)).rejects.toThrow(/empty layout/i);
    expect(fetchImpl).not.toHaveBeenCalled();
    expect(backend.loadLayoutJson).not.toHaveBeenCalled();
  });

  it('throws cleanly when loadLayoutJson returns ok: false', async () => {
    const backend = {
      exportLayoutJson: vi.fn(async () => '{"nodes":[]}'),
      loadLayoutJson: vi.fn(async () => ({ ok: false, state: makeFakeState(12) })),
    } as unknown as OptimizerBackend;
    const fetchImpl = vi.fn(
      async () => new Response(JSON.stringify({ layoutJson: '{"nodes":[{"id":2}]}' }), { status: 200 }),
    ) as typeof fetch;

    const client = new RemoteRefineClient('http://localhost:8787/refine', fetchImpl);
    await expect(client.refine(backend)).rejects.toThrow(/failed to load/i);
    expect(backend.loadLayoutJson).toHaveBeenCalledWith('{"nodes":[{"id":2}]}');
  });

  it('rejects immediately on pre-aborted signal without calling fetch', async () => {
    const backend = makeMockBackend('{"nodes":[]}');
    const fetchImpl = vi.fn() as typeof fetch;
    const controller = new AbortController();
    controller.abort(new Error('cancelled by user'));

    const client = new RemoteRefineClient('http://localhost:8787/refine', fetchImpl);
    await expect(client.refine(backend, { signal: controller.signal })).rejects.toThrow(/cancelled by user/);
    expect(fetchImpl).not.toHaveBeenCalled();
    expect(backend.loadLayoutJson).not.toHaveBeenCalled();
  });

  it('aborts a stalled fetch when timeoutMs expires without calling loadLayoutJson', async () => {
    const backend = makeMockBackend('{"nodes":[]}');
    const fetchImpl = vi.fn((_url: string | URL | Request, init?: RequestInit) => {
      return new Promise<Response>((_resolve, reject) => {
        init?.signal?.addEventListener('abort', () => {
          reject(init.signal?.reason instanceof Error ? init.signal.reason : new Error('aborted'));
        });
      });
    }) as typeof fetch;

    const client = new RemoteRefineClient('http://localhost:8787/refine', fetchImpl);
    await expect(client.refine(backend, { timeoutMs: 25 })).rejects.toThrow(/timed out/i);
    expect(backend.loadLayoutJson).not.toHaveBeenCalled();
  });

  it('forwards options, seed, and budgetMs verbatim in POST body', async () => {
    const refinedState = makeFakeState(8);
    const backend = makeMockBackend('{"nodes":[]}', refinedState);
    const options = {
      initialTemp: 25,
      coolingRate: 0.99935,
      autoShrink: true,
      enableLP: true,
      enableDynamicPorts: true,
      autoManagePylons: true,
      maxIterations: 5000,
    };
    const fetchImpl = vi.fn(async (_url: string | URL | Request, init?: RequestInit) => {
      expect(JSON.parse(String(init?.body))).toEqual({
        layoutJson: '{"nodes":[]}',
        budgetMs: 2000,
        seed: 7,
        options,
      });
      return new Response(JSON.stringify({ layoutJson: '{"nodes":[]}' }), { status: 200 });
    }) as typeof fetch;

    const client = new RemoteRefineClient('http://localhost:8787/refine', fetchImpl);
    await client.refine(backend, { budgetMs: 2000, seed: 7, options });
    expect(fetchImpl).toHaveBeenCalledTimes(1);
  });
});
