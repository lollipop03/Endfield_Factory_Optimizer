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

    const controller = new AbortController();
    let timer: ReturnType<typeof setTimeout> | undefined;
    const onExternalAbort = () => controller.abort(opts.signal?.reason);
    if (opts.signal) {
      if (opts.signal.aborted) {
        controller.abort(opts.signal.reason);
      } else {
        opts.signal.addEventListener('abort', onExternalAbort, { once: true });
      }
    }
    if (opts.timeoutMs !== undefined && opts.timeoutMs > 0) {
      timer = setTimeout(() => controller.abort(new Error(`Remote refine timed out after ${opts.timeoutMs} ms.`)), opts.timeoutMs);
    }

    let response: Response;
    try {
      response = await this.fetchImpl(this.endpointUrl, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify(body),
        signal: controller.signal,
      });
    } finally {
      if (timer !== undefined) clearTimeout(timer);
      opts.signal?.removeEventListener('abort', onExternalAbort);
    }

    if (!response.ok) {
      throw new Error(`Remote refine failed with HTTP ${response.status}.`);
    }

    const payload = (await response.json()) as Partial<RemoteRefineResponse> | null;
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
