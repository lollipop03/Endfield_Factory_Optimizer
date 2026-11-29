import {
  getNodeHeight,
  getNodeWidth,
  getNodeWorldPorts,
  type CatalogConstants,
  type FacilityNode,
  type FacilityType,
  type Port,
  type TransportKind,
} from '@/domain';

export const CELL_SIZE = 24;

export interface Camera2D {
  /** World coordinate (in pixels) at the center of the canvas. */
  targetX: number;
  targetY: number;
  zoom: number;
}

export interface PortHit {
  nodeId: number;
  portIdx: number;
  isOutput: boolean;
  kind: TransportKind;
}

export function screenToWorld(
  sx: number,
  sy: number,
  canvasWidth: number,
  canvasHeight: number,
  camera: Camera2D,
): { x: number; y: number } {
  return {
    x: (sx - canvasWidth / 2) / camera.zoom + camera.targetX,
    y: (sy - canvasHeight / 2) / camera.zoom + camera.targetY,
  };
}

export function screenToGrid(
  sx: number,
  sy: number,
  canvasWidth: number,
  canvasHeight: number,
  camera: Camera2D,
): { gx: number; gy: number } {
  const w = screenToWorld(sx, sy, canvasWidth, canvasHeight, camera);
  return { gx: w.x / CELL_SIZE, gy: w.y / CELL_SIZE };
}

export function isCompactLogisticsJunction(
  node: FacilityNode,
  constants: CatalogConstants,
): boolean {
  const isJunction =
    node.typeId === constants.logConvergerId ||
    node.typeId === constants.logSplitterId ||
    node.typeId === constants.logConditionerId ||
    node.typeId === constants.logPipeConvergerId ||
    node.typeId === constants.logPipeSplitterId ||
    node.typeId === constants.logPipeConditionerId;
  return isJunction && getNodeWidth(node) === 1 && getNodeHeight(node) === 1;
}

export function getPortGuiSizeCells(node: FacilityNode, constants: CatalogConstants): number {
  return isCompactLogisticsJunction(node, constants) ? 1 / 3 : 1;
}

export function getPortHitRadiusCells(node: FacilityNode, constants: CatalogConstants): number {
  return isCompactLogisticsJunction(node, constants) ? 0.24 : 0.45;
}

export function getPortCenter(
  node: FacilityNode,
  port: Port,
  constants: CatalogConstants,
): { cx: number; cy: number } {
  let cx = port.x + 0.5;
  let cy = port.y + 0.5;
  if (isCompactLogisticsJunction(node, constants)) {
    const offset = 1 / 3;
    cx += port.dx * offset;
    cy += port.dy * offset;
  }
  return { cx, cy };
}

export function getWorldInputsForNode(
  node: FacilityNode,
  facilityMap: Map<string, FacilityType>,
): Port[] {
  const ft = facilityMap.get(node.typeId);
  if (!ft) return [];
  return getNodeWorldPorts(node, ft.inputPorts);
}

export function getWorldOutputsForNode(
  node: FacilityNode,
  facilityMap: Map<string, FacilityType>,
): Port[] {
  const ft = facilityMap.get(node.typeId);
  if (!ft) return [];
  return getNodeWorldPorts(node, ft.outputPorts);
}

export function hitTestPort(
  node: FacilityNode,
  gx: number,
  gy: number,
  isOutput: boolean,
  facilityMap: Map<string, FacilityType>,
  constants: CatalogConstants,
  requiredKind?: TransportKind,
): number {
  const ports = isOutput
    ? getWorldOutputsForNode(node, facilityMap)
    : getWorldInputsForNode(node, facilityMap);
  const r = getPortHitRadiusCells(node, constants);
  const r2 = r * r;
  for (let i = 0; i < ports.length; i++) {
    if (requiredKind && ports[i].kind !== requiredKind) continue;
    const { cx, cy } = getPortCenter(node, ports[i], constants);
    const dx = gx - cx;
    const dy = gy - cy;
    if (dx * dx + dy * dy < r2) {
      return i;
    }
  }
  return -1;
}

export function isConduitInletType(typeId: string, constants: CatalogConstants): boolean {
  return typeId === constants.pipeLoader1Id || typeId === constants.pipeLoader2Id;
}

export function isConduitOutletType(typeId: string, constants: CatalogConstants): boolean {
  return typeId === constants.pipeUnloader1Id || typeId === constants.pipeUnloader2Id;
}

export function isExternalFluidExtractorType(typeId: string, constants: CatalogConstants): boolean {
  return (
    typeId === constants.pump1Id ||
    typeId === constants.pump2Id ||
    typeId === constants.gasPump1Id
  );
}

export function getConduitSocketCenter(node: FacilityNode): { cx: number; cy: number } {
  return {
    cx: node.x + getNodeWidth(node) / 2,
    cy: node.y + getNodeHeight(node) / 2,
  };
}

export function hitTestConduitSocket(
  node: FacilityNode,
  gx: number,
  gy: number,
  constants: CatalogConstants,
  requiredOutput?: boolean,
): PortHit | null {
  const isInlet = isConduitInletType(node.typeId, constants);
  const isOutlet = isConduitOutletType(node.typeId, constants);
  if (!isInlet && !isOutlet) return null;
  const isOutput = isInlet; // Conduit Inlet sends underground -> Conduit Outlet receives
  if (requiredOutput !== undefined && isOutput !== requiredOutput) return null;

  const { cx, cy } = getConduitSocketCenter(node);
  const dx = gx - cx;
  const dy = gy - cy;
  if (dx * dx + dy * dy < 0.48 * 0.48) {
    return { nodeId: node.id, portIdx: -1, isOutput, kind: 'conduit' };
  }
  return null;
}

export function hitTestTopmost(
  nodes: FacilityNode[],
  gx: number,
  gy: number,
  facilityMap: Map<string, FacilityType>,
  constants: CatalogConstants,
): { port: PortHit | null; nodeId: number | null } {
  for (let i = nodes.length - 1; i >= 0; i--) {
    const node = nodes[i];
    const conduitHit = hitTestConduitSocket(node, gx, gy, constants);
    if (conduitHit) {
      return { port: conduitHit, nodeId: node.id };
    }
    const outIdx = hitTestPort(node, gx, gy, true, facilityMap, constants);
    if (outIdx !== -1) {
      const outs = getWorldOutputsForNode(node, facilityMap);
      return {
        port: { nodeId: node.id, portIdx: outIdx, isOutput: true, kind: outs[outIdx].kind },
        nodeId: node.id,
      };
    }
    const inIdx = hitTestPort(node, gx, gy, false, facilityMap, constants);
    if (inIdx !== -1) {
      const ins = getWorldInputsForNode(node, facilityMap);
      return {
        port: { nodeId: node.id, portIdx: inIdx, isOutput: false, kind: ins[inIdx].kind },
        nodeId: node.id,
      };
    }
    const w = getNodeWidth(node);
    const h = getNodeHeight(node);
    if (gx >= node.x && gx <= node.x + w && gy >= node.y && gy <= node.y + h) {
      return { port: null, nodeId: node.id };
    }
  }
  return { port: null, nodeId: null };
}

export function computeFitCamera(
  gridW: number,
  gridH: number,
  canvasWidth: number,
  canvasHeight: number,
): Camera2D {
  const padCells = 4;
  const worldW = (gridW + padCells) * CELL_SIZE;
  const worldH = (gridH + padCells) * CELL_SIZE;
  const zoomX = canvasWidth / Math.max(1, worldW);
  const zoomY = canvasHeight / Math.max(1, worldH);
  const zoom = Math.max(0.25, Math.min(2.5, Math.min(zoomX, zoomY)));
  return {
    targetX: (gridW * CELL_SIZE) / 2,
    targetY: (gridH * CELL_SIZE) / 2,
    zoom,
  };
}
