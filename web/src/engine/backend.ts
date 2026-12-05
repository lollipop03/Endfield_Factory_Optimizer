import type {
  Catalog,
  FinishSummary,
  LiveFrame,
  OptimizerOptions,
  RegionMode,
  SessionState,
  WolongConfigUpdate,
} from '@/domain';

/**
 * Extensible optimizer backend contract.
 * Currently implemented by the local Web Worker + Emscripten WASM engine,
 * and cleanly swappable for future MT-WASM or remote/local native backends.
 */
export interface OptimizerBackend {
  init(): Promise<{ catalog: Catalog; state: SessionState }>;
  dispose(): void;
  onLiveFrame(listener: (frame: LiveFrame) => void): () => void;
  onStateChange(listener: (state: SessionState, summary?: FinishSummary) => void): () => void;
  initEmpty(width: number, height: number): Promise<SessionState>;
  loadLayoutJson(jsonText: string): Promise<{ ok: boolean; state: SessionState }>;
  exportLayoutJson(): Promise<string>;
  addFacility(typeId: string, gx: number, gy: number): Promise<{ id: number; state: SessionState }>;
  moveFacility(nodeId: number, gx: number, gy: number): Promise<SessionState>;
  rotateFacility(nodeId: number): Promise<SessionState>;
  removeFacility(nodeId: number): Promise<SessionState>;
  setFacilityPinned(nodeId: number, pinned: boolean): Promise<SessionState>;
  addConnection(
    srcNodeId: number,
    srcPortIdx: number,
    dstNodeId: number,
    dstPortIdx: number,
  ): Promise<SessionState>;
  removeConnectionsOnPort(nodeId: number, portIdx: number, isOutput: boolean): Promise<SessionState>;
  addConduitLink(inletNodeId: number, outletNodeId: number): Promise<SessionState>;
  removeConduitLinksForNode(nodeId: number): Promise<SessionState>;
  setGridDimensions(width: number, height: number, reheatIfRunning: boolean): Promise<SessionState>;
  setIOLineConfig(northLen: number, westLen: number): Promise<SessionState>;
  setRegionMode(region: RegionMode): Promise<SessionState>;
  setWolongConfig(config: WolongConfigUpdate): Promise<SessionState>;
  setOptions(options: Partial<OptimizerOptions>): Promise<SessionState>;
  setStepsPerBatch(steps: number): Promise<void>;
  startSingleThread(): Promise<void>;
  startParallel(threads: number, maxIter: number): Promise<void>;
  stop(): Promise<SessionState>;
  applyBestValid(): Promise<SessionState>;
  reset(): Promise<SessionState>;
  undo(): Promise<SessionState>;
}
