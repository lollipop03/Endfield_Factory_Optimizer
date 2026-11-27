import createEndfieldModule from '../wasm/generated/endfield_wasm.js';
import type { WasmOptimizerHandle } from '../types/wasm';
import type {
  Catalog,
  FinishSummary,
  LiveFrame,
  OptimizerOptions,
  SessionState,
} from '../types/optimizer';

type WorkerCommand =
  | { id: number; type: 'init' }
  | { id: number; type: 'initEmpty'; width: number; height: number }
  | { id: number; type: 'loadLayoutJson'; jsonText: string }
  | { id: number; type: 'exportLayoutJson' }
  | { id: number; type: 'addFacility'; typeId: string; gx: number; gy: number }
  | { id: number; type: 'moveFacility'; nodeId: number; gx: number; gy: number }
  | { id: number; type: 'rotateFacility'; nodeId: number }
  | { id: number; type: 'removeFacility'; nodeId: number }
  | {
      id: number;
      type: 'addConnection';
      srcNodeId: number;
      srcPortIdx: number;
      dstNodeId: number;
      dstPortIdx: number;
    }
  | { id: number; type: 'removeConnectionsOnPort'; nodeId: number; portIdx: number; isOutput: boolean }
  | { id: number; type: 'setGridDimensions'; width: number; height: number; reheatIfRunning: boolean }
  | { id: number; type: 'setIOLineConfig'; northLen: number; westLen: number }
  | { id: number; type: 'setOptions'; options: Partial<OptimizerOptions> }
  | { id: number; type: 'setStepsPerBatch'; steps: number }
  | { id: number; type: 'startSingleThread' }
  | { id: number; type: 'startParallel'; threads: number; maxIter: number }
  | { id: number; type: 'stop' }
  | { id: number; type: 'applyBestValid' }
  | { id: number; type: 'reset' }
  | { id: number; type: 'undo' };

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
let lastFrameEmitAt = 0;

// Use MessageChannel for zero-delay yielding (avoids 4ms nested setTimeout clamping)
const yieldChannel = new MessageChannel();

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
}

function scheduleNextTick(): void {
  if (loopActive) {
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

function startLoop(): void {
  if (loopActive) return;
  loopActive = true;
  lastFrameEmitAt = 0;
  scheduleNextTick();
}

async function handleCommand(cmd: WorkerCommand): Promise<unknown> {
  switch (cmd.type) {
    case 'init': {
      if (!optimizer) {
        const mod = await createEndfieldModule();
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
    case 'setGridDimensions': {
      requireOptimizer().setGridDimensions(cmd.width, cmd.height, cmd.reheatIfRunning);
      return readFullState(!loopActive);
    }
    case 'setIOLineConfig': {
      requireOptimizer().setIOLineConfig(cmd.northLen, cmd.westLen);
      return readFullState(!loopActive);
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
      startLoop();
      return null;
    }
    case 'startParallel': {
      requireOptimizer().startParallel(cmd.threads, cmd.maxIter);
      startLoop();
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
