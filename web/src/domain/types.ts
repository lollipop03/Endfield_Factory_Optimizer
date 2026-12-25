export type TransportKind = 'conveyor' | 'pipe' | 'conduit';

export type RegionMode = 'valley_iv' | 'wolong';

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
  wolongOnly: boolean;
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
  pump1Id: string;
  pump2Id: string;
  gasPump1Id: string;
  pipeLoader1Id: string;
  pipeLoader2Id: string;
  pipeUnloader1Id: string;
  pipeUnloader2Id: string;
  udPipeMaxDistance: number;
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
  autoManagePylons: boolean;
  minIOLength: number;
  maxIOLength: number;
}

export interface LocaleTable {
  facilities: Record<string, string>;
  items: Record<string, string>;
}

export type CatalogLocales = Record<string, LocaleTable>;

export interface Catalog {
  facilities: FacilityType[];
  locales?: CatalogLocales;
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
  pinned?: boolean;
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
  region: RegionMode;
  lengths: number[];
  waterSides: [boolean, boolean, boolean, boolean]; // [N, E, S, W]
  maxBusPorts: number;
  maxBusSections: number;
}

export interface WolongConfigUpdate {
  waterSides: [boolean, boolean, boolean, boolean];
  maxBusPorts?: number;
  maxBusSections?: number;
}

export interface OptimizerOptions {
  initialTemp: number;
  coolingRate: number;
  autoShrink: boolean;
  enableLP: boolean;
  enableDynamicPorts: boolean;
  autoManagePylons: boolean;
  maxIterations: number;
  seed?: number;
  budgetMs?: number;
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
  regionPenalty?: number;
  busPenalty?: number;
  waterPenalty?: number;
  conduitPenalty?: number;
  region?: RegionMode;
  isSingleThreadRunning: boolean;
  isParallelRunning: boolean;
  isOptimizing: boolean;
  canUndo: boolean;
  supportsParallel: boolean;
  phase?: string;
  progressPercent?: number;
}

export interface FinishSummary {
  appliedBestValid: boolean;
  lpApplied: boolean;
  lpReverted: boolean;
  lpSkippedInvalid: boolean;
  lpAreaSaved?: number;
  lpLinesFolded?: number;
  pylonsAdded?: number;
  pylonsRemoved?: number;
}

export interface LayoutDiagnostics {
  overlappingNodeIds: number[];
  oobNodeIds: number[];
  unpoweredNodeIds: number[];
  illegalRegionNodeIds: number[];
  invalidValleyIONodeIds: number[];
  activeBusNodeIds: number[];
  invalidBusNodeIds: number[];
  invalidWaterNodeIds: number[];
  invalidConduitNetIndices: number[];
}

export interface ParetoPoint {
  gridW: number;
  gridH: number;
  area: number;
  routedLength: number;
  bends: number;
  energy: number;
}

export interface SessionState {
  grid: { width: number; height: number };
  ioLines: IOLineConfig;
  nodes: FacilityNode[];
  nets: LogicNet[];
  routedNets: RoutedNet[];
  options: OptimizerOptions;
  stats: OptimizerStats;
  diagnostics?: LayoutDiagnostics;
  paretoFrontier?: ParetoPoint[];
}

/** Live-frame update emitted at ~25 Hz during active SA with poses, nets, routing, and stats. */
export interface LiveFrame {
  grid: { width: number; height: number };
  poses: [number, number, number, number][]; // [id, x, y, rotation]
  nets?: LogicNet[];
  routedNets?: RoutedNet[];
  stats: OptimizerStats;
}
