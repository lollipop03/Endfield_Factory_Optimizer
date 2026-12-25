import type { OptimizerOptions, SessionState } from '@/domain';
import type { OptimizerBackend } from './backend';

export interface RemoteRefineRequest {
  layoutJson: string;
  budgetMs?: number;
  seed?: number;
  options?: Partial<OptimizerOptions>;
}

export interface RemoteRefineResponse {
  layoutJson: string;
}

export interface RemoteRefineOptions {
  budgetMs?: number;
  seed?: number;
  options?: Partial<OptimizerOptions>;
  timeoutMs?: number;
  signal?: AbortSignal;
}

/**
 * Optional client for an external/local refine service using OptimizerBackend
 * checkpoint export/load without coupling the core WASM engine to networking.
 */
export class RemoteRefineClient {
  private readonly endpointUrl: string;
  private readonly fetchImpl: typeof fetch;

  constructor(endpointUrl: string, fetchImpl: typeof fetch = globalThis.fetch) {
    this.endpointUrl = endpointUrl;
    this.fetchImpl = fetchImpl;
  }

  async refine(backend: OptimizerBackend, opts: RemoteRefineOptions = {}): Promise<SessionState> {
    const layoutJson = await backend.exportLayoutJson();
    if (!layoutJson) {
      throw new Error('Cannot refine remotely: exportLayoutJson returned an empty layout (optimizer may be running).');
    }

    const body: RemoteRefineRequest = {
      layoutJson,
      ...(opts.budgetMs !== undefined ? { budgetMs: opts.budgetMs } : {}),
      ...(opts.seed !== undefined ? { seed: opts.seed } : {}),
      ...(opts.options !== undefined ? { options: opts.options } : {}),
    };

    if (opts.signal?.aborted) {
      throw opts.signal.reason instanceof Error
        ? opts.signal.reason
        : new Error('Remote refine aborted before request.');
    }

    const controller = new AbortController();
    let timer: ReturnType<typeof setTimeout> | undefined;
    const onExternalAbort = () => controller.abort(opts.signal?.reason);
    if (opts.signal) {
      opts.signal.addEventListener('abort', onExternalAbort, { once: true });
    }
    if (opts.timeoutMs !== undefined && opts.timeoutMs > 0) {
      timer = setTimeout(() => controller.abort(new Error(`Remote refine timed out after ${opts.timeoutMs} ms.`)), opts.timeoutMs);
    }

    let payload: Partial<RemoteRefineResponse> | null;
    try {
      const response = await this.fetchImpl(this.endpointUrl, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify(body),
        signal: controller.signal,
      });
      if (!response.ok) {
        throw new Error(`Remote refine failed with HTTP ${response.status}.`);
      }
      payload = (await response.json()) as Partial<RemoteRefineResponse> | null;
    } finally {
      if (timer !== undefined) clearTimeout(timer);
      opts.signal?.removeEventListener('abort', onExternalAbort);
    }

    if (!payload || typeof payload.layoutJson !== 'string' || payload.layoutJson.length === 0) {
      throw new Error('Remote refine returned an invalid response payload (missing non-empty layoutJson).');
    }

    const { ok, state } = await backend.loadLayoutJson(payload.layoutJson);
    if (!ok) {
      throw new Error('Remote refine layout failed to load into backend.');
    }
    return state;
  }
}
