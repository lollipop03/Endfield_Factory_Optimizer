export type TransportKind = 'conveyor' | 'pipe';

export interface Port {
  x: number;
  y: number;
  dx: number;
  dy: number;
  kind: TransportKind;
}

export interface FacilityType {
  id: string;
  displayName: string;
  powerConsumption: number;
  powerSupplyReach: number;
  tier: number;
  gridW: number;
  gridH: number;
  inputPorts: Port[];
  outputPorts: Port[];
  conveyorInputPorts: Port[];
  conveyorOutputPorts: Port[];
  waterPipeInputPorts: Port[];
  waterPipeOutputPorts: Port[];
}

export interface CatalogConstants {
  pylonId: string;
  xiranitePylonId: string;
  pylonRange: number;
  logBridgeId: string;
  logConvergerId: string;
  logSplitterId: string;
  logConditionerId: string;
  logPipeBridgeId: string;
  logPipeConvergerId: string;
  logPipeSplitterId: string;
  logPipeConditionerId: string;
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
  transport: TransportKind;
}

export interface RoutedNet {
  netIdx: number;
  success: boolean;
  length: number;
  bends: number;
  intersections: number;
  srcPortIdx: number;
  dstPortIdx: number;
  transport: TransportKind;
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
  lpAreaSaved?: number;
  lpLinesFolded?: number;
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
