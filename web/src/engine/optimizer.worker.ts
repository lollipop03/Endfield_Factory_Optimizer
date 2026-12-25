import type { Catalog, FinishSummary, LiveFrame, SessionState } from '@/domain';
import type { WorkerCommand } from './protocol';
import type { EndfieldWasmModule, WasmOptimizerHandle } from './wasm.types';

interface StepResult {
  shrunk: boolean;
  finished: boolean;
  isOptimizing: boolean;
  iteration: number;
  gridW: number;
  gridH: number;
  summary?: FinishSummary;
}

const FRAME_EMIT_INTERVAL_MS = 40; // ~25 Hz live pose updates to avoid competing with SA CPU

let optimizer: WasmOptimizerHandle | null = null;
let stepsPerBatch = 50;
let loopActive = false;
let loopMode: 'single' | 'parallel' = 'single';
let pollTimer: ReturnType<typeof setTimeout> | null = null;
let lastFrameEmitAt = 0;

// Use MessageChannel for zero-delay yielding (avoids 4ms nested setTimeout clamping)
const yieldChannel = new MessageChannel();

type WasmFactory = (moduleOverrides?: Record<string, unknown>) => Promise<EndfieldWasmModule>;

async function importWasmFactory(scriptUrl: string): Promise<WasmFactory> {
  const modNs = (await import(/* @vite-ignore */ scriptUrl)) as { default: WasmFactory };
  return modNs.default;
}

async function loadWasmModule(wasmBaseUrl: string): Promise<EndfieldWasmModule> {
  const canUseThreads =
    Boolean(self.crossOriginIsolated) && typeof SharedArrayBuffer !== 'undefined';

  if (canUseThreads) {
    try {
      const threadsUrl = new URL('endfield_wasm_threads.js', wasmBaseUrl).href;
      const createThreadedModule = await importWasmFactory(threadsUrl);
      return await createThreadedModule();
    } catch (err) {
      console.warn(
        '[optimizer.worker] Failed to load threaded WASM build; falling back to single-threaded WASM:',
        err,
      );
    }
  }

  const singleUrl = new URL('endfield_wasm.js', wasmBaseUrl).href;
  const createSingleModule = await importWasmFactory(singleUrl);
  return await createSingleModule();
}

function requireOptimizer(): WasmOptimizerHandle {
  if (!optimizer) {
    throw new Error('WASM optimizer has not been initialized');
  }
  return optimizer;
}

function readFullState(includeRouting = true): SessionState {
  return JSON.parse(requireOptimizer().getStateJson(includeRouting)) as SessionState;
}

function stopLoop(): void {
  loopActive = false;
  if (pollTimer !== null) {
    clearTimeout(pollTimer);
    pollTimer = null;
  }
}

function scheduleNextTick(): void {
  if (!loopActive) return;
  if (loopMode === 'parallel') {
    pollTimer = setTimeout(() => {
      pollTimer = null;
      runOptimizationSlice();
    }, FRAME_EMIT_INTERVAL_MS);
  } else {
    yieldChannel.port2.postMessage(null);
  }
}

function runOptimizationSlice(): void {
  if (!loopActive || !optimizer) return;

  const now = performance.now();
  const shouldEmitFrame = now - lastFrameEmitAt >= FRAME_EMIT_INTERVAL_MS;

  // Keep syncDisplayState=false for intermediate slices to eliminate unnecessary copies
  const step = JSON.parse(
    optimizer.stepOptimization(stepsPerBatch, false),
  ) as StepResult;

  if (step.finished || !step.isOptimizing) {
    loopActive = false;
    const state = readFullState(true);
    self.postMessage({
      type: 'state',
      state,
      summary: step.summary,
    });
    return;
  }

  if (shouldEmitFrame || step.shrunk) {
    lastFrameEmitAt = now;
    const frame = JSON.parse(optimizer.getLiveFrameJson()) as LiveFrame;
    self.postMessage({ type: 'liveFrame', frame });
  }

  scheduleNextTick();
}

yieldChannel.port1.onmessage = () => {
  runOptimizationSlice();
};

function startLoop(mode: 'single' | 'parallel'): void {
  stopLoop();
  loopMode = mode;
  loopActive = true;
  lastFrameEmitAt = 0;
  scheduleNextTick();
}

async function handleCommand(cmd: WorkerCommand): Promise<unknown> {
  switch (cmd.type) {
    case 'init': {
      if (!optimizer) {
        const wasmBaseUrl = cmd.wasmBaseUrl ?? new URL('./wasm/', self.location.href).href;
        const mod = await loadWasmModule(wasmBaseUrl);
        optimizer = new mod.WasmOptimizer();
      }
      const opt = requireOptimizer();
      const catalog = JSON.parse(opt.getCatalogJson()) as Catalog;
      stepsPerBatch = catalog.defaults.stepsPerFrame;
      const state = readFullState(true);
      return { catalog, state };
    }
    case 'initEmpty': {
      stopLoop();
      requireOptimizer().initEmpty(cmd.width, cmd.height);
      return readFullState(true);
    }
    case 'loadLayoutJson': {
      stopLoop();
      const ok = requireOptimizer().loadLayoutJson(cmd.jsonText);
      return { ok, state: readFullState(true) };
    }
    case 'exportLayoutJson': {
      if (loopActive) {
        throw new Error('Cannot export layout while optimization is running');
      }
      return requireOptimizer().exportLayoutJson();
    }
    case 'addFacility': {
      stopLoop();
      const id = requireOptimizer().addFacility(cmd.typeId, cmd.gx, cmd.gy);
      return { id, state: readFullState(true) };
    }
    case 'moveFacility': {
      requireOptimizer().moveFacility(cmd.nodeId, cmd.gx, cmd.gy);
      return readFullState(true);
    }
    case 'rotateFacility': {
      stopLoop();
      requireOptimizer().rotateFacility(cmd.nodeId);
      return readFullState(true);
    }
    case 'removeFacility': {
      stopLoop();
      requireOptimizer().removeFacility(cmd.nodeId);
      return readFullState(true);
    }
    case 'setFacilityPinned': {
      stopLoop();
      requireOptimizer().setFacilityPinned(cmd.nodeId, cmd.pinned);
      return readFullState(true);
    }
    case 'addConnection': {
      stopLoop();
      requireOptimizer().addConnection(
        cmd.srcNodeId,
        cmd.srcPortIdx,
        cmd.dstNodeId,
        cmd.dstPortIdx,
      );
      return readFullState(true);
    }
    case 'removeConnectionsOnPort': {
      stopLoop();
      requireOptimizer().removeConnectionsOnPort(cmd.nodeId, cmd.portIdx, cmd.isOutput);
      return readFullState(true);
    }
    case 'addConduitLink': {
      stopLoop();
      requireOptimizer().addConduitLink(cmd.inletNodeId, cmd.outletNodeId);
      return readFullState(true);
    }
    case 'removeConduitLinksForNode': {
      stopLoop();
      requireOptimizer().removeConduitLinksForNode(cmd.nodeId);
      return readFullState(true);
    }
    case 'setGridDimensions': {
      requireOptimizer().setGridDimensions(cmd.width, cmd.height, cmd.reheatIfRunning);
      return readFullState(!loopActive);
    }
    case 'setIOLineConfig': {
      requireOptimizer().setIOLineConfig(cmd.northLen, cmd.westLen);
      return readFullState(!loopActive);
    }
    case 'setRegionMode': {
      stopLoop();
      requireOptimizer().setRegionMode(cmd.region);
      return readFullState(true);
    }
    case 'setWolongConfig': {
      stopLoop();
      requireOptimizer().setWolongConfigJson(JSON.stringify(cmd.config));
      return readFullState(true);
    }
    case 'setOptions': {
      requireOptimizer().setOptionsJson(JSON.stringify(cmd.options));
      return readFullState(!loopActive);
    }
    case 'setStepsPerBatch': {
      stepsPerBatch = Math.max(1, Math.min(500, Math.round(cmd.steps)));
      return null;
    }
    case 'startSingleThread': {
      requireOptimizer().startSingleThread();
      // Push updated node list and initial routing immediately before first live frame.
      self.postMessage({ type: 'state', state: readFullState(true) });
      startLoop('single');
      return null;
    }
    case 'startParallel': {
      requireOptimizer().startParallel(cmd.threads, cmd.maxIter);
      self.postMessage({ type: 'state', state: readFullState(true) });
      startLoop('parallel');
      return null;
    }
    case 'stop': {
      stopLoop();
      requireOptimizer().stopOptimization();
      return readFullState(true);
    }
    case 'applyBestValid': {
      stopLoop();
      requireOptimizer().applyBestValid();
      return readFullState(true);
    }
    case 'reset': {
      stopLoop();
      requireOptimizer().reset();
      return readFullState(true);
    }
    case 'undo': {
      stopLoop();
      requireOptimizer().undo();
      return readFullState(true);
    }
  }
}

self.onmessage = async (event: MessageEvent<WorkerCommand>) => {
  const cmd = event.data;
  try {
    const result = await handleCommand(cmd);
    self.postMessage({ type: 'response', id: cmd.id, ok: true, result });
  } catch (err) {
    const message = err instanceof Error ? err.message : String(err);
    self.postMessage({ type: 'response', id: cmd.id, ok: false, error: message });
  }
};
