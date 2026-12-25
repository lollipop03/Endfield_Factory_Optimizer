import type {
  Catalog,
  FinishSummary,
  LiveFrame,
  OptimizerOptions,
  RegionMode,
  SessionState,
  WolongConfigUpdate,
} from '@/domain';
import type { OptimizerBackend } from './backend';
import type {
  WorkerCommandInput,
  WorkerCommandMap,
  WorkerInboundMessage,
} from './protocol';

interface PendingRequest {
  resolve: (value: unknown) => void;
  reject: (err: Error) => void;
}

export class WorkerWasmBackend implements OptimizerBackend {
  private worker: Worker;
  private nextId = 1;
  private pending = new Map<number, PendingRequest>();
  private commandQueue: Promise<unknown> = Promise.resolve();
  private liveFrameListeners = new Set<(frame: LiveFrame) => void>();
  private stateListeners = new Set<(state: SessionState, summary?: FinishSummary) => void>();

  constructor(workerFactory?: () => Worker) {
    this.worker = workerFactory
      ? workerFactory()
      : new Worker(new URL('./optimizer.worker.ts', import.meta.url), {
          type: 'module',
        });
    this.worker.onmessage = (event: MessageEvent<WorkerInboundMessage>) => {
      const msg = event.data;
      if (msg.type === 'liveFrame') {
        for (const listener of this.liveFrameListeners) {
          listener(msg.frame);
        }
        return;
      }
      if (msg.type === 'state') {
        for (const listener of this.stateListeners) {
          listener(msg.state, msg.summary);
        }
        return;
      }
      const req = this.pending.get(msg.id);
      if (!req) return;
      this.pending.delete(msg.id);
      if (msg.ok) {
        req.resolve(msg.result);
      } else {
        req.reject(new Error(msg.error ?? 'Worker command failed'));
      }
    };
    this.worker.onerror = (event: ErrorEvent) => {
      const err = new Error(event.message || 'Optimizer worker error');
      for (const req of this.pending.values()) {
        req.reject(err);
      }
      this.pending.clear();
    };
  }

  private call<C extends WorkerCommandInput>(
    payload: C,
  ): Promise<WorkerCommandMap[C['type']]['result']> {
    const run = (): Promise<WorkerCommandMap[C['type']]['result']> => {
      const id = this.nextId++;
      return new Promise((resolve, reject) => {
        this.pending.set(id, {
          resolve: (v) => resolve(v as WorkerCommandMap[C['type']]['result']),
          reject,
        });
        this.worker.postMessage({ ...payload, id });
      });
    };
    const next = this.commandQueue.then(run, run);
    this.commandQueue = next.catch(() => undefined);
    return next;
  }

  init(): Promise<{ catalog: Catalog; state: SessionState }> {
    const wasmBaseUrl =
      typeof document !== 'undefined'
        ? new URL('./wasm/', document.baseURI).href
        : './wasm/';
    return this.call({ type: 'init', wasmBaseUrl });
  }

  dispose(): void {
    this.worker.terminate();
    this.pending.clear();
    this.liveFrameListeners.clear();
    this.stateListeners.clear();
  }

  onLiveFrame(listener: (frame: LiveFrame) => void): () => void {
    this.liveFrameListeners.add(listener);
    return () => this.liveFrameListeners.delete(listener);
  }

  onStateChange(listener: (state: SessionState, summary?: FinishSummary) => void): () => void {
    this.stateListeners.add(listener);
    return () => this.stateListeners.delete(listener);
  }

  initEmpty(width: number, height: number): Promise<SessionState> {
    return this.call({ type: 'initEmpty', width, height });
  }

  loadLayoutJson(jsonText: string): Promise<{ ok: boolean; state: SessionState }> {
    return this.call({ type: 'loadLayoutJson', jsonText });
  }

  exportLayoutJson(): Promise<string> {
    return this.call({ type: 'exportLayoutJson' });
  }

  addFacility(typeId: string, gx: number, gy: number): Promise<{ id: number; state: SessionState }> {
    return this.call({ type: 'addFacility', typeId, gx, gy });
  }

  moveFacility(nodeId: number, gx: number, gy: number): Promise<SessionState> {
    return this.call({ type: 'moveFacility', nodeId, gx, gy });
  }

  rotateFacility(nodeId: number): Promise<SessionState> {
    return this.call({ type: 'rotateFacility', nodeId });
  }

  removeFacility(nodeId: number): Promise<SessionState> {
    return this.call({ type: 'removeFacility', nodeId });
  }

  setFacilityPinned(nodeId: number, pinned: boolean): Promise<SessionState> {
    return this.call({ type: 'setFacilityPinned', nodeId, pinned });
  }

  addConnection(
    srcNodeId: number,
    srcPortIdx: number,
    dstNodeId: number,
    dstPortIdx: number,
  ): Promise<SessionState> {
    return this.call({ type: 'addConnection', srcNodeId, srcPortIdx, dstNodeId, dstPortIdx });
  }

  removeConnectionsOnPort(nodeId: number, portIdx: number, isOutput: boolean): Promise<SessionState> {
    return this.call({ type: 'removeConnectionsOnPort', nodeId, portIdx, isOutput });
  }

  addConduitLink(inletNodeId: number, outletNodeId: number): Promise<SessionState> {
    return this.call({ type: 'addConduitLink', inletNodeId, outletNodeId });
  }

  removeConduitLinksForNode(nodeId: number): Promise<SessionState> {
    return this.call({ type: 'removeConduitLinksForNode', nodeId });
  }

  setGridDimensions(width: number, height: number, reheatIfRunning: boolean): Promise<SessionState> {
    return this.call({ type: 'setGridDimensions', width, height, reheatIfRunning });
  }

  setIOLineConfig(northLen: number, westLen: number): Promise<SessionState> {
    return this.call({ type: 'setIOLineConfig', northLen, westLen });
  }

  setRegionMode(region: RegionMode): Promise<SessionState> {
    return this.call({ type: 'setRegionMode', region });
  }

  setWolongConfig(config: WolongConfigUpdate): Promise<SessionState> {
    return this.call({ type: 'setWolongConfig', config });
  }

  setOptions(options: Partial<OptimizerOptions>): Promise<SessionState> {
    return this.call({ type: 'setOptions', options });
  }

  setStepsPerBatch(steps: number): Promise<void> {
    return this.call({ type: 'setStepsPerBatch', steps });
  }

  startSingleThread(): Promise<void> {
    return this.call({ type: 'startSingleThread' });
  }

  startParallel(threads: number, maxIter: number): Promise<void> {
    return this.call({ type: 'startParallel', threads, maxIter });
  }

  stop(): Promise<SessionState> {
    return this.call({ type: 'stop' });
  }

  applyBestValid(): Promise<SessionState> {
    return this.call({ type: 'applyBestValid' });
  }

  reset(): Promise<SessionState> {
    return this.call({ type: 'reset' });
  }

  undo(): Promise<SessionState> {
    return this.call({ type: 'undo' });
  }
}

export function createOptimizerBackend(): OptimizerBackend {
  return new WorkerWasmBackend();
}
