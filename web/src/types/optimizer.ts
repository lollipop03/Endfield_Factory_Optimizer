export interface Port {
  x: number;
  y: number;
  dx: number;
  dy: number;
}

export interface FacilityType {
  id: string;
  displayName: string;
  powerConsumption: number;
  tier: number;
  gridW: number;
  gridH: number;
  inputPorts: Port[];
  outputPorts: Port[];
}

export interface CatalogConstants {
  pylonId: string;
  pylonRange: number;
  logBridgeId: string;
  logConvergerId: string;
  logSplitterId: string;
  loaderId: string;
  unloaderId: string;
  depotBusPortId: string;
  depotBusSectionId: string;
}

export interface OptimizerDefaults {
  gridWidth: number;
  gridHeight: number;
  guiMinGridSize: number;
  guiMaxGridSize: number;
  initialTemp: number;
  minInitialTemp: number;
  maxInitialTemp: number;
  coolingRate: number;
  minCoolingRate: number;
  maxCoolingRate: number;
  stepsPerFrame: number;
  minStepsPerFrame: number;
  maxStepsPerFrame: number;
  defaultThreads: number;
  minThreads: number;
  maxThreads: number;
  autoShrink: boolean;
  enableLP: boolean;
  enableDynamicPorts: boolean;
  minIOLength: number;
  maxIOLength: number;
}

export interface Catalog {
  facilities: FacilityType[];
  constants: CatalogConstants;
  defaults: OptimizerDefaults;
  counts: {
    facilities: number;
    items: number;
    recipes: number;
  };
  supportsParallel: boolean;
}

export interface FacilityNode {
  id: number;
  typeId: string;
  baseW: number;
  baseH: number;
  x: number;
  y: number;
  rotation: number;
  recipeId: string;
}

export interface LogicNet {
  srcId: number;
  dstId: number;
  itemId: string;
  srcPortIdx: number;
  dstPortIdx: number;
}

export interface RoutedNet {
  netIdx: number;
  success: boolean;
  length: number;
  bends: number;
  intersections: number;
  srcPortIdx: number;
  dstPortIdx: number;
  path: [number, number][];
}

export interface IOLineConfig {
  enabled: boolean;
  lengths: number[];
}

export interface OptimizerOptions {
  initialTemp: number;
  coolingRate: number;
  autoShrink: boolean;
  enableLP: boolean;
  enableDynamicPorts: boolean;
  maxIterations: number;
}

export interface OptimizerStats {
  temperature: number;
  iteration: number;
  energy: number;
  bestEnergy: number | null;
  hasBest: boolean;
  hasBestValid: boolean;
  bestValidGridW: number;
  bestValidGridH: number;
  gridW: number;
  gridH: number;
  isValid: boolean;
  wireLen: number;
  overlap: number;
  oob: number;
  unrouted: number;
  bends: number;
  powerPenalty: number;
  ioLinePenalty: number;
  isSingleThreadRunning: boolean;
  isParallelRunning: boolean;
  isOptimizing: boolean;
  canUndo: boolean;
  supportsParallel: boolean;
}

export interface FinishSummary {
  appliedBestValid: boolean;
  lpApplied: boolean;
  lpReverted: boolean;
  lpSkippedInvalid: boolean;
}

export interface SessionState {
  grid: { width: number; height: number };
  ioLines: IOLineConfig;
  nodes: FacilityNode[];
  nets: LogicNet[];
  routedNets: RoutedNet[];
  options: OptimizerOptions;
  stats: OptimizerStats;
}

/** Compact live-frame update emitted at ~25 Hz during active SA without routing bloat. */
export interface LiveFrame {
  grid: { width: number; height: number };
  poses: [number, number, number, number][]; // [id, x, y, rotation]
  stats: OptimizerStats;
}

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
  addConnection(srcNodeId: number, srcPortIdx: number, dstNodeId: number, dstPortIdx: number): Promise<SessionState>;
  removeConnectionsOnPort(nodeId: number, portIdx: number, isOutput: boolean): Promise<SessionState>;
  setGridDimensions(width: number, height: number, reheatIfRunning: boolean): Promise<SessionState>;
  setIOLineConfig(northLen: number, westLen: number): Promise<SessionState>;
  setOptions(options: Partial<OptimizerOptions>): Promise<SessionState>;
  setStepsPerBatch(steps: number): Promise<void>;
  startSingleThread(): Promise<void>;
  startParallel(threads: number, maxIter: number): Promise<void>;
  stop(): Promise<SessionState>;
  applyBestValid(): Promise<SessionState>;
  reset(): Promise<SessionState>;
  undo(): Promise<SessionState>;
}

/** Effective width after applying 90-degree increments (mirrors FacilityNode::getW). */
export function getNodeWidth(node: Pick<FacilityNode, 'baseW' | 'baseH' | 'rotation'>): number {
  return node.rotation === 90 || node.rotation === 270 ? node.baseH : node.baseW;
}

/** Effective height after applying 90-degree increments (mirrors FacilityNode::getH). */
export function getNodeHeight(node: Pick<FacilityNode, 'baseW' | 'baseH' | 'rotation'>): number {
  return node.rotation === 90 || node.rotation === 270 ? node.baseW : node.baseH;
}

/** Transforms local facility ports into world grid coordinates (mirrors FacilityNode::getWorldPorts). */
export function getNodeWorldPorts(node: FacilityNode, locals: Port[]): Port[] {
  const { x, y, baseW, baseH, rotation } = node;
  return locals.map((p) => {
    let rx = p.x;
    let ry = p.y;
    let rdx = p.dx;
    let rdy = p.dy;
    if (rotation === 90) {
      rx = baseH - 1 - p.y;
      ry = p.x;
      rdx = -p.dy;
      rdy = p.dx;
    } else if (rotation === 180) {
      rx = baseW - 1 - p.x;
      ry = baseH - 1 - p.y;
      rdx = -p.dx;
      rdy = -p.dy;
    } else if (rotation === 270) {
      rx = p.y;
      ry = baseW - 1 - p.x;
      rdx = p.dy;
      rdy = -p.dx;
    }
    return { x: x + rx, y: y + ry, dx: rdx, dy: rdy };
  });
}

export function applyLiveFrameToState(prev: SessionState, frame: LiveFrame): SessionState {
  const poseMap = new Map<number, [number, number, number]>();
  for (const [id, x, y, rotation] of frame.poses) {
    poseMap.set(id, [x, y, rotation]);
  }
  const nodes = prev.nodes.map((node) => {
    const pose = poseMap.get(node.id);
    if (!pose) return node;
    if (node.x === pose[0] && node.y === pose[1] && node.rotation === pose[2]) {
      return node;
    }
    return { ...node, x: pose[0], y: pose[1], rotation: pose[2] };
  });
  return {
    ...prev,
    grid: frame.grid,
    nodes,
    stats: frame.stats,
  };
}
