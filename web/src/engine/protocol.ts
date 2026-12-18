import type {
  Catalog,
  FinishSummary,
  LiveFrame,
  OptimizerOptions,
  RegionMode,
  SessionState,
  WolongConfigUpdate,
} from '@/domain';

export interface WorkerCommandMap {
  init: { payload: { wasmBaseUrl?: string } | undefined; result: { catalog: Catalog; state: SessionState } };
  initEmpty: { payload: { width: number; height: number }; result: SessionState };
  loadLayoutJson: { payload: { jsonText: string }; result: { ok: boolean; state: SessionState } };
  exportLayoutJson: { payload: undefined; result: string };
  addFacility: {
    payload: { typeId: string; gx: number; gy: number };
    result: { id: number; state: SessionState };
  };
  moveFacility: { payload: { nodeId: number; gx: number; gy: number }; result: SessionState };
  rotateFacility: { payload: { nodeId: number }; result: SessionState };
  removeFacility: { payload: { nodeId: number }; result: SessionState };
  setFacilityPinned: { payload: { nodeId: number; pinned: boolean }; result: SessionState };
  addConnection: {
    payload: { srcNodeId: number; srcPortIdx: number; dstNodeId: number; dstPortIdx: number };
    result: SessionState;
  };
  removeConnectionsOnPort: {
    payload: { nodeId: number; portIdx: number; isOutput: boolean };
    result: SessionState;
  };
  addConduitLink: {
    payload: { inletNodeId: number; outletNodeId: number };
    result: SessionState;
  };
  removeConduitLinksForNode: {
    payload: { nodeId: number };
    result: SessionState;
  };
  setGridDimensions: {
    payload: { width: number; height: number; reheatIfRunning: boolean };
    result: SessionState;
  };
  setIOLineConfig: { payload: { northLen: number; westLen: number }; result: SessionState };
  setRegionMode: { payload: { region: RegionMode }; result: SessionState };
  setWolongConfig: { payload: { config: WolongConfigUpdate }; result: SessionState };
  setOptions: { payload: { options: Partial<OptimizerOptions> }; result: SessionState };
  setStepsPerBatch: { payload: { steps: number }; result: void };
  startSingleThread: { payload: undefined; result: void };
  startParallel: { payload: { threads: number; maxIter: number }; result: void };
  stop: { payload: undefined; result: SessionState };
  applyBestValid: { payload: undefined; result: SessionState };
  reset: { payload: undefined; result: SessionState };
  undo: { payload: undefined; result: SessionState };
}

export type WorkerCommandType = keyof WorkerCommandMap;

export type WorkerCommand = {
  [K in WorkerCommandType]: WorkerCommandMap[K]['payload'] extends undefined
    ? { id: number; type: K }
    : { id: number; type: K } & WorkerCommandMap[K]['payload'];
}[WorkerCommandType];

export type WorkerCommandInput = {
  [K in WorkerCommandType]: WorkerCommandMap[K]['payload'] extends undefined
    ? { type: K }
    : { type: K } & WorkerCommandMap[K]['payload'];
}[WorkerCommandType];

export interface WorkerResponse {
  type: 'response';
  id: number;
  ok: boolean;
  result?: unknown;
  error?: string;
}

export interface WorkerLiveFrameMessage {
  type: 'liveFrame';
  frame: LiveFrame;
}

export interface WorkerStateMessage {
  type: 'state';
  state: SessionState;
  summary?: FinishSummary;
}

export type WorkerInboundMessage = WorkerResponse | WorkerLiveFrameMessage | WorkerStateMessage;
