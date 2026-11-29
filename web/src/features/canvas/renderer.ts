import {
  getNodeHeight,
  getNodeWidth,
  type Catalog,
  type FacilityNode,
  type FacilityType,
  type SessionState,
} from '@/domain';
import { getFacilityRgb, rgba } from './colors';
import {
  CELL_SIZE,
  getPortCenter,
  getPortGuiSizeCells,
  getWorldInputsForNode,
  getWorldOutputsForNode,
  type Camera2D,
  type PortHit,
} from './viewportGeometry';

export interface RenderOverlayState {
  selectedNodeId: number | null;
  hoveredPort: PortHit | null;
  connectingFrom: PortHit | null;
  pointerGrid: { gx: number; gy: number } | null;
  dragPreview: { typeId: string; gx: number; gy: number } | null;
  dragOverride: { nodeId: number; x: number; y: number } | null;
}

const DIR_N = 1;
const DIR_W = 3;

export function renderFactoryCanvas(
  ctx: CanvasRenderingContext2D,
  width: number,
  height: number,
  camera: Camera2D,
  state: SessionState,
  catalog: Catalog,
  facilityMap: Map<string, FacilityType>,
  overlay: RenderOverlayState,
): void {
  ctx.save();
  ctx.fillStyle = '#19191e';
  ctx.fillRect(0, 0, width, height);

  // Camera transform: world pixels -> screen pixels
  ctx.translate(width / 2, height / 2);
  ctx.scale(camera.zoom, camera.zoom);
  ctx.translate(-camera.targetX, -camera.targetY);

  drawGrid(ctx, state.grid.width, state.grid.height);
  drawIOLines(ctx, state.ioLines.lengths, state.grid.width, state.grid.height);

  // Apply temporary drag coordinate override without mutating state
  const nodes = overlay.dragOverride
    ? state.nodes.map((n) =>
        n.id === overlay.dragOverride!.nodeId
          ? { ...n, x: overlay.dragOverride!.x, y: overlay.dragOverride!.y }
          : n,
      )
    : state.nodes;

  const nodeById = new Map<number, FacilityNode>();
  for (const n of nodes) nodeById.set(n.id, n);

  const showRoutes = !state.stats.isOptimizing && state.routedNets.length > 0;
  drawConnections(ctx, nodes, nodeById, state, catalog, facilityMap, overlay, showRoutes);
  if (showRoutes) {
    drawRoutes(ctx, state);
  }
  drawFacilities(ctx, nodes, catalog, facilityMap, overlay);

  if (overlay.dragPreview) {
    drawDragPreview(ctx, overlay.dragPreview, facilityMap);
  }

  ctx.restore();
}

function drawGrid(ctx: CanvasRenderingContext2D, gridW: number, gridH: number): void {
  const maxW = gridW * CELL_SIZE;
  const maxH = gridH * CELL_SIZE;

  ctx.strokeStyle = 'rgba(70, 74, 90, 0.45)';
  ctx.lineWidth = 1;
  ctx.beginPath();
  for (let x = 0; x <= gridW; x++) {
    const px = x * CELL_SIZE;
    ctx.moveTo(px, 0);
    ctx.lineTo(px, maxH);
  }
  for (let y = 0; y <= gridH; y++) {
    const py = y * CELL_SIZE;
    ctx.moveTo(0, py);
    ctx.lineTo(maxW, py);
  }
  ctx.stroke();

  // Bounding outline
  ctx.strokeStyle = 'rgba(80, 160, 255, 0.85)';
  ctx.lineWidth = 2;
  ctx.strokeRect(0, 0, maxW, maxH);
}

function drawIOLines(
  ctx: CanvasRenderingContext2D,
  lengths: number[],
  gridW: number,
  gridH: number,
): void {
  const northLen = Math.min(lengths[DIR_N] ?? 0, gridW);
  const westLen = Math.min(lengths[DIR_W] ?? 0, gridH);
  if (northLen <= 0 && westLen <= 0) return;

  const fillCol = 'rgba(0, 200, 255, 0.16)';
  const slotCol = 'rgba(0, 220, 255, 0.24)';
  const borderCol = 'rgba(0, 220, 255, 0.72)';
  const tickCol = 'rgba(0, 220, 255, 0.48)';

  if (northLen > 0) {
    const w = northLen * CELL_SIZE;
    ctx.fillStyle = fillCol;
    ctx.fillRect(0, -CELL_SIZE, w, CELL_SIZE);

    ctx.fillStyle = slotCol;
    for (let x = 0; x + 3 <= northLen; x += 3) {
      ctx.fillRect(x * CELL_SIZE, -CELL_SIZE, 3 * CELL_SIZE, CELL_SIZE);
    }

    ctx.strokeStyle = tickCol;
    ctx.lineWidth = 1;
    ctx.beginPath();
    for (let x = 1; x < northLen; x++) {
      ctx.moveTo(x * CELL_SIZE, -CELL_SIZE);
      ctx.lineTo(x * CELL_SIZE, 0);
    }
    ctx.stroke();

    ctx.strokeStyle = borderCol;
    ctx.lineWidth = 1.5;
    ctx.strokeRect(0, -CELL_SIZE, w, CELL_SIZE);

    ctx.fillStyle = 'rgba(0, 220, 255, 0.85)';
    ctx.font = '600 9px system-ui, sans-serif';
    ctx.textAlign = 'left';
    ctx.textBaseline = 'middle';
    ctx.fillText('N-IO', 4, -CELL_SIZE / 2);
  }

  if (westLen > 0) {
    const h = westLen * CELL_SIZE;
    ctx.fillStyle = fillCol;
    ctx.fillRect(-CELL_SIZE, 0, CELL_SIZE, h);

    ctx.fillStyle = slotCol;
    for (let y = 0; y + 3 <= westLen; y += 3) {
      ctx.fillRect(-CELL_SIZE, y * CELL_SIZE, CELL_SIZE, 3 * CELL_SIZE);
    }

    ctx.strokeStyle = tickCol;
    ctx.lineWidth = 1;
    ctx.beginPath();
    for (let y = 1; y < westLen; y++) {
      ctx.moveTo(-CELL_SIZE, y * CELL_SIZE);
      ctx.lineTo(0, y * CELL_SIZE);
    }
    ctx.stroke();

    ctx.strokeStyle = borderCol;
    ctx.lineWidth = 1.5;
    ctx.strokeRect(-CELL_SIZE, 0, CELL_SIZE, h);

    ctx.fillStyle = 'rgba(0, 220, 255, 0.85)';
    ctx.font = '600 9px system-ui, sans-serif';
    ctx.textAlign = 'center';
    ctx.textBaseline = 'middle';
    ctx.fillText('W', -CELL_SIZE / 2, CELL_SIZE * 0.5);
  }
}

function drawFacilities(
  ctx: CanvasRenderingContext2D,
  nodes: FacilityNode[],
  catalog: Catalog,
  facilityMap: Map<string, FacilityType>,
  overlay: RenderOverlayState,
): void {
  const { constants } = catalog;

  // Draw pylon supply ranges underneath facility bodies so labels remain legible
  for (const n of nodes) {
    const ft = facilityMap.get(n.typeId);
    const reach =
      ft && ft.powerSupplyReach > 0
        ? ft.powerSupplyReach
        : n.typeId === constants.pylonId || n.typeId === constants.xiranitePylonId
          ? constants.pylonRange - 1
          : 0;
    if (reach <= 0) continue;
    const x = (n.x - reach) * CELL_SIZE;
    const y = (n.y - reach) * CELL_SIZE;
    const rw = (getNodeWidth(n) + 2 * reach) * CELL_SIZE;
    const rh = (getNodeHeight(n) + 2 * reach) * CELL_SIZE;
    ctx.fillStyle = 'rgba(80, 160, 255, 0.14)';
    ctx.fillRect(x, y, rw, rh);
    ctx.strokeStyle = 'rgba(100, 200, 255, 0.58)';
    ctx.lineWidth = 1.5;
    ctx.strokeRect(x, y, rw, rh);
  }

  for (const n of nodes) {
    const px = n.x * CELL_SIZE;
    const py = n.y * CELL_SIZE;
    const w = getNodeWidth(n) * CELL_SIZE;
    const h = getNodeHeight(n) * CELL_SIZE;
    const rgb = getFacilityRgb(n.typeId);
    const selected = overlay.selectedNodeId === n.id;

    ctx.fillStyle = rgba(rgb, 0.7);
    ctx.fillRect(px, py, w, h);

    ctx.strokeStyle = selected ? '#ffffff' : rgba(rgb, 1);
    ctx.lineWidth = selected ? 2.5 : 1.5;
    ctx.strokeRect(px, py, w, h);

    // Ports: square markers for conveyor belts, circular markers for water/fluid pipes
    const portSizeCells = getPortGuiSizeCells(n, constants);
    const portSizePx = portSizeCells * CELL_SIZE;

    const drawPortMarker = (
      cx: number,
      cy: number,
      isOutput: boolean,
      isPipe: boolean,
      hovered: boolean,
      dimmed: boolean,
    ) => {
      const alphaFill = dimmed ? 0.14 : hovered ? 0.86 : 0.48;
      const alphaStroke = dimmed ? 0.25 : 0.95;
      if (isPipe) {
        const radius = portSizePx * 0.42;
        ctx.fillStyle = isOutput
          ? `rgba(59, 130, 246, ${alphaFill})`
          : `rgba(34, 211, 238, ${alphaFill})`;
        ctx.strokeStyle = isOutput
          ? `rgba(96, 165, 250, ${alphaStroke})`
          : `rgba(103, 232, 249, ${alphaStroke})`;
        ctx.lineWidth = 1.5;
        ctx.beginPath();
        ctx.arc(cx * CELL_SIZE, cy * CELL_SIZE, radius, 0, Math.PI * 2);
        ctx.fill();
        ctx.stroke();
      } else {
        const tx = (cx - portSizeCells / 2) * CELL_SIZE;
        const ty = (cy - portSizeCells / 2) * CELL_SIZE;
        ctx.fillStyle = isOutput
          ? `rgba(220, 80, 80, ${alphaFill})`
          : `rgba(80, 220, 80, ${alphaFill})`;
        ctx.strokeStyle = isOutput
          ? `rgba(255, 70, 70, ${alphaStroke})`
          : `rgba(60, 255, 60, ${alphaStroke})`;
        ctx.lineWidth = 1.25;
        ctx.fillRect(tx, ty, portSizePx, portSizePx);
        ctx.strokeRect(tx, ty, portSizePx, portSizePx);
      }
    };

    const connecting = overlay.connectingFrom;
    const inPorts = getWorldInputsForNode(n, facilityMap);
    for (let i = 0; i < inPorts.length; i++) {
      const p = inPorts[i];
      const hovered =
        overlay.hoveredPort?.nodeId === n.id &&
        overlay.hoveredPort.portIdx === i &&
        !overlay.hoveredPort.isOutput;
      const dimmed = Boolean(connecting && (!connecting.isOutput || connecting.kind !== p.kind));
      const { cx, cy } = getPortCenter(n, p, constants);
      drawPortMarker(cx, cy, false, p.kind === 'pipe', hovered, dimmed);
    }

    const outPorts = getWorldOutputsForNode(n, facilityMap);
    for (let i = 0; i < outPorts.length; i++) {
      const p = outPorts[i];
      const hovered =
        overlay.hoveredPort?.nodeId === n.id &&
        overlay.hoveredPort.portIdx === i &&
        overlay.hoveredPort.isOutput;
      const dimmed = Boolean(connecting && (connecting.isOutput || connecting.kind !== p.kind));
      const { cx, cy } = getPortCenter(n, p, constants);
      drawPortMarker(cx, cy, true, p.kind === 'pipe', hovered, dimmed);
    }

    // Label (skip verbose labels on tiny 1x1 logistics blocks)
    const ft = facilityMap.get(n.typeId);
    const label = ft ? ft.displayName : n.typeId;
    if (w >= CELL_SIZE * 2) {
      ctx.fillStyle = '#ffffff';
      ctx.font = '600 10px system-ui, sans-serif';
      ctx.textAlign = 'center';
      ctx.textBaseline = 'middle';
      ctx.fillText(label, px + w / 2, py + h / 2, w - 6);
    }
  }
}

function drawConnections(
  ctx: CanvasRenderingContext2D,
  _nodes: FacilityNode[],
  nodeById: Map<number, FacilityNode>,
  state: SessionState,
  catalog: Catalog,
  facilityMap: Map<string, FacilityType>,
  overlay: RenderOverlayState,
  showRouteStatus: boolean,
): void {
  const { constants } = catalog;
  const routeByNetIdx = new Map<number, (typeof state.routedNets)[number]>();
  if (showRouteStatus) {
    for (const r of state.routedNets) {
      routeByNetIdx.set(r.netIdx, r);
    }
  }

  for (let i = 0; i < state.nets.length; i++) {
    const net = state.nets[i];
    const a = nodeById.get(net.srcId);
    const b = nodeById.get(net.dstId);
    if (!a || !b) continue;

    const routed = routeByNetIdx.get(i);
    const success = routed ? routed.success : true;
    const srcPortIdx = routed && routed.srcPortIdx >= 0 ? routed.srcPortIdx : net.srcPortIdx;
    const dstPortIdx = routed && routed.dstPortIdx >= 0 ? routed.dstPortIdx : net.dstPortIdx;

    let sx = (a.x + getNodeWidth(a) / 2) * CELL_SIZE;
    let sy = (a.y + getNodeHeight(a) / 2) * CELL_SIZE;
    let ex = (b.x + getNodeWidth(b) / 2) * CELL_SIZE;
    let ey = (b.y + getNodeHeight(b) / 2) * CELL_SIZE;

    if (srcPortIdx >= 0) {
      const outs = getWorldOutputsForNode(a, facilityMap);
      if (srcPortIdx < outs.length) {
        const c = getPortCenter(a, outs[srcPortIdx], constants);
        sx = c.cx * CELL_SIZE;
        sy = c.cy * CELL_SIZE;
      }
    }
    if (dstPortIdx >= 0) {
      const ins = getWorldInputsForNode(b, facilityMap);
      if (dstPortIdx < ins.length) {
        const c = getPortCenter(b, ins[dstPortIdx], constants);
        ex = c.cx * CELL_SIZE;
        ey = c.cy * CELL_SIZE;
      }
    }

    if (success) {
      ctx.strokeStyle =
        net.transport === 'pipe' ? 'rgba(56, 200, 255, 0.34)' : 'rgba(255, 255, 110, 0.28)';
      ctx.lineWidth = 1.25;
      ctx.beginPath();
      ctx.moveTo(sx, sy);
      ctx.lineTo(ex, ey);
      ctx.stroke();
    } else {
      ctx.strokeStyle = 'rgba(255, 60, 60, 0.85)';
      ctx.lineWidth = 3;
      ctx.beginPath();
      ctx.moveTo(sx, sy);
      ctx.lineTo(sx, ey);
      ctx.lineTo(ex, ey);
      ctx.stroke();

      ctx.fillStyle = '#ff3c3c';
      ctx.beginPath();
      ctx.arc(sx, sy, 3.5, 0, Math.PI * 2);
      ctx.arc(ex, ey, 3.5, 0, Math.PI * 2);
      ctx.fill();
    }
  }

  // Live wire preview while dragging from a port
  if (overlay.connectingFrom && overlay.pointerGrid) {
    const srcNode = nodeById.get(overlay.connectingFrom.nodeId);
    if (srcNode) {
      const ports = overlay.connectingFrom.isOutput
        ? getWorldOutputsForNode(srcNode, facilityMap)
        : getWorldInputsForNode(srcNode, facilityMap);
      const port = ports[overlay.connectingFrom.portIdx];
      if (port) {
        const c = getPortCenter(srcNode, port, constants);
        ctx.strokeStyle =
          overlay.connectingFrom.kind === 'pipe'
            ? 'rgba(40, 210, 255, 0.92)'
            : 'rgba(170, 255, 110, 0.88)';
        ctx.lineWidth = 2;
        ctx.beginPath();
        ctx.moveTo(c.cx * CELL_SIZE, c.cy * CELL_SIZE);
        ctx.lineTo(overlay.pointerGrid.gx * CELL_SIZE, overlay.pointerGrid.gy * CELL_SIZE);
        ctx.stroke();
      }
    }
  }
}

function drawRoutes(ctx: CanvasRenderingContext2D, state: SessionState): void {
  ctx.lineJoin = 'round';
  ctx.lineCap = 'round';

  const drawLayer = (isPipeLayer: boolean) => {
    // Wider ground conveyor belts render underneath narrower overhead water pipes.
    ctx.strokeStyle = isPipeLayer ? 'rgba(40, 205, 255, 0.95)' : 'rgba(0, 225, 115, 0.78)';
    ctx.fillStyle = isPipeLayer ? 'rgba(125, 235, 255, 0.98)' : 'rgba(0, 195, 95, 0.92)';
    ctx.lineWidth = isPipeLayer ? 3.2 : 6.4;
    const jointRadius = isPipeLayer ? 2.1 : 3.2;

    for (const rNet of state.routedNets) {
      if (!rNet.success || rNet.path.length < 2) continue;
      if ((rNet.transport === 'pipe') !== isPipeLayer) continue;

      ctx.beginPath();
      ctx.moveTo((rNet.path[0][0] + 0.5) * CELL_SIZE, (rNet.path[0][1] + 0.5) * CELL_SIZE);
      for (let i = 1; i < rNet.path.length; i++) {
        ctx.lineTo((rNet.path[i][0] + 0.5) * CELL_SIZE, (rNet.path[i][1] + 0.5) * CELL_SIZE);
      }
      ctx.stroke();

      for (let i = 0; i < rNet.path.length; i++) {
        const px = (rNet.path[i][0] + 0.5) * CELL_SIZE;
        const py = (rNet.path[i][1] + 0.5) * CELL_SIZE;
        ctx.beginPath();
        ctx.arc(px, py, jointRadius, 0, Math.PI * 2);
        ctx.fill();
      }
    }
  };

  drawLayer(false); // Pass 1: Conveyor belts underneath (wider)
  drawLayer(true);  // Pass 2: Water pipes on top (narrower)
}

function drawDragPreview(
  ctx: CanvasRenderingContext2D,
  preview: { typeId: string; gx: number; gy: number },
  facilityMap: Map<string, FacilityType>,
): void {
  const ft = facilityMap.get(preview.typeId);
  if (!ft) return;
  const rgb = getFacilityRgb(preview.typeId);
  const px = preview.gx * CELL_SIZE;
  const py = preview.gy * CELL_SIZE;
  const w = ft.gridW * CELL_SIZE;
  const h = ft.gridH * CELL_SIZE;

  ctx.fillStyle = rgba(rgb, 0.28);
  ctx.fillRect(px, py, w, h);
  ctx.strokeStyle = rgba(rgb, 0.95);
  ctx.lineWidth = 2.2;
  ctx.strokeRect(px, py, w, h);
}
