export interface WasmOptimizerHandle {
  getCatalogJson(): string;
  getStateJson(includeRouting: boolean): string;
  getLiveFrameJson(): string;
  initEmpty(width: number, height: number): void;
  loadLayoutJson(jsonText: string): boolean;
  exportLayoutJson(): string;
  addFacility(typeId: string, gx: number, gy: number): number;
  moveFacility(nodeId: number, gx: number, gy: number): boolean;
  rotateFacility(nodeId: number): boolean;
  removeFacility(nodeId: number): boolean;
  setFacilityPinned(nodeId: number, pinned: boolean): boolean;
  addConnection(srcNodeId: number, srcPortIdx: number, dstNodeId: number, dstPortIdx: number): boolean;
  removeConnectionsOnPort(nodeId: number, portIdx: number, isOutput: boolean): boolean;
  addConduitLink(inletNodeId: number, outletNodeId: number): boolean;
  removeConduitLinksForNode(nodeId: number): boolean;
  setGridDimensions(width: number, height: number, reheatIfRunning: boolean): void;
  setIOLineConfig(northLen: number, westLen: number): void;
  setRegionMode(mode: string): void;
  setWolongConfigJson(jsonText: string): boolean;
  setOptionsJson(jsonText: string): boolean;
  startSingleThread(): void;
  startParallel(threads: number, maxIter: number): void;
  stepOptimization(batchSteps: number, syncDisplayState: boolean): string;
  stopOptimization(): void;
  applyBestValid(): boolean;
  reset(): void;
  undo(): void;
  delete(): void;
}

export interface EndfieldWasmModule {
  WasmOptimizer: new () => WasmOptimizerHandle;
}
