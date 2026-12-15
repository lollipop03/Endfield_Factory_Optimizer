import {
  buildNodeIssuesMap,
  getFacilityNameById,
  getInvalidConduitNetSet,
  getIssueShortTag,
  getNodeHeight,
  getNodeWidth,
  isSevereNodeIssue,
  UI_MESSAGES,
  type Catalog,
  type FacilityNode,
  type FacilityType,
  type IOLineConfig,
  type Language,
  type LayoutDiagnostics,
  type NodeIssueKind,
  type SessionState,
} from '@/domain';
import { getFacilityRgb, rgba } from './colors';
import type { FacilityImageCache } from './facilityImages';
import {
  CELL_SIZE,
  getConduitSocketCenter,
  getPortCenter,
  getPortGuiSizeCells,
  getWorldInputsForNode,
  getWorldOutputsForNode,
  isConduitInletType,
  isConduitOutletType,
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
  lang: Language = 'en',
  imageCache?: FacilityImageCache,
): void {
  ctx.save();
  ctx.fillStyle = '#19191e';
  ctx.fillRect(0, 0, width, height);

  // Camera transform: world pixels -> screen pixels
  ctx.translate(width / 2, height / 2);
  ctx.scale(camera.zoom, camera.zoom);
  ctx.translate(-camera.targetX, -camera.targetY);

  drawGrid(ctx, state.grid.width, state.grid.height);
  drawIOLines(ctx, state.ioLines, state.grid.width, state.grid.height, lang);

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
  const activeDiagnostics = !state.stats.isOptimizing ? state.diagnostics : undefined;
  drawConnections(
    ctx,
    nodes,
    nodeById,
    state,
    catalog,
    facilityMap,
    showRoutes,
    activeDiagnostics,
  );
  if (showRoutes) {
    drawRoutes(ctx, state);
  }
  drawFacilities(
    ctx,
    nodes,
    state.ioLines,
    catalog,
    facilityMap,
    overlay,
    lang,
    imageCache,
    activeDiagnostics,
  );
  drawConnectingPreview(ctx, nodeById, catalog, facilityMap, overlay);

  if (overlay.dragPreview) {
    drawDragPreview(ctx, overlay.dragPreview, facilityMap, imageCache);
  }

  ctx.restore();

  if (overlay.hoveredPort) {
    drawHoveredPortTooltip(
      ctx,
      width,
      height,
      camera,
      nodeById,
      catalog,
      facilityMap,
      overlay.hoveredPort,
      lang,
    );
  }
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
  ioLines: IOLineConfig,
  gridW: number,
  gridH: number,
  lang: Language,
): void {
  const t = UI_MESSAGES[lang];
  if (ioLines.region === 'wolong') {
    const sides = ioLines.waterSides ?? [false, false, false, false];
    const bandCells = 3;
    const drawWaterBand = (
      xCells: number,
      yCells: number,
      wCells: number,
      hCells: number,
      label: string,
    ) => {
      const px = xCells * CELL_SIZE;
      const py = yCells * CELL_SIZE;
      const pw = wCells * CELL_SIZE;
      const ph = hCells * CELL_SIZE;

      ctx.fillStyle = 'rgba(14, 165, 233, 0.14)';
      ctx.fillRect(px, py, pw, ph);

      ctx.save();
      ctx.setLineDash([6, 4]);
      ctx.strokeStyle = 'rgba(56, 189, 248, 0.78)';
      ctx.lineWidth = 1.5;
      ctx.strokeRect(px, py, pw, ph);
      ctx.restore();

      ctx.fillStyle = 'rgba(125, 211, 252, 0.9)';
      ctx.font = '600 10px system-ui, sans-serif';
      ctx.textAlign = 'center';
      ctx.textBaseline = 'middle';
      ctx.fillText(label, px + pw / 2, py + ph / 2);
    };

    if (sides[0]) drawWaterBand(0, -bandCells, gridW, bandCells, t.canvasWaterBand[0]);
    if (sides[1]) drawWaterBand(gridW, 0, bandCells, gridH, t.canvasWaterBand[1]);
    if (sides[2]) drawWaterBand(0, gridH, gridW, bandCells, t.canvasWaterBand[2]);
    if (sides[3]) drawWaterBand(-bandCells, 0, bandCells, gridH, t.canvasWaterBand[3]);
    return;
  }

  const lengths = ioLines.lengths;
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
    ctx.fillText(t.canvasNorthIO, 4, -CELL_SIZE / 2);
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
    ctx.fillText(t.canvasWestIO, -CELL_SIZE / 2, CELL_SIZE * 0.5);
  }
}

function drawFacilityArtwork(
  ctx: CanvasRenderingContext2D,
  img: HTMLImageElement,
  px: number,
  py: number,
  w: number,
  h: number,
  padX: number,
  padTop: number,
  padBottom: number,
): void {
  const natW = img.naturalWidth || 128;
  const natH = img.naturalHeight || 128;
  const availW = Math.max(4, w - padX * 2);
  const availH = Math.max(4, h - padTop - padBottom);
  const scale = Math.min(availW / natW, availH / natH);
  const drawW = natW * scale;
  const drawH = natH * scale;
  const cx = px + padX + availW / 2;
  const cy = py + padTop + availH / 2;
  ctx.drawImage(img, cx - drawW / 2, cy - drawH / 2, drawW, drawH);
}

function drawNodeDiagnostics(
  ctx: CanvasRenderingContext2D,
  px: number,
  py: number,
  w: number,
  h: number,
  issues: NodeIssueKind[],
): void {
  const severe = issues.some(isSevereNodeIssue);
  const tint = severe ? 'rgba(239, 68, 68, 0.16)' : 'rgba(245, 158, 11, 0.14)';
  const stroke = severe ? 'rgba(248, 113, 113, 0.96)' : 'rgba(251, 191, 36, 0.96)';
  const pillBg = severe ? 'rgba(153, 27, 27, 0.94)' : 'rgba(120, 53, 15, 0.94)';
  const pillText = severe ? '#fee2e2' : '#fef3c7';

  ctx.save();
  ctx.fillStyle = tint;
  ctx.fillRect(px, py, w, h);

  ctx.setLineDash([5, 3]);
  ctx.strokeStyle = stroke;
  ctx.lineWidth = 2.2;
  ctx.strokeRect(px + 1, py + 1, Math.max(1, w - 2), Math.max(1, h - 2));
  ctx.setLineDash([]);

  const tag =
    issues.length > 1
      ? `${getIssueShortTag(issues[0])}+${issues.length - 1}`
      : getIssueShortTag(issues[0]);
  ctx.font = '700 8.5px ui-monospace, SFMono-Regular, Menlo, monospace';
  const pillW = Math.min(w - 2, ctx.measureText(tag).width + 7);
  const pillH = 12;
  const pillX = px + Math.max(1, w - pillW - 2);
  const pillY = py + 2;

  ctx.fillStyle = pillBg;
  ctx.strokeStyle = stroke;
  ctx.lineWidth = 1;
  ctx.fillRect(pillX, pillY, pillW, pillH);
  ctx.strokeRect(pillX, pillY, pillW, pillH);

  ctx.fillStyle = pillText;
  ctx.textAlign = 'center';
  ctx.textBaseline = 'middle';
  ctx.fillText(tag, pillX + pillW / 2, pillY + pillH / 2 + 0.5, pillW - 3);
  ctx.restore();
}

function drawPinnedIndicator(
  ctx: CanvasRenderingContext2D,
  px: number,
  py: number,
  w: number,
  h: number,
): void {
  ctx.save();
  ctx.strokeStyle = 'rgba(56, 189, 248, 0.85)';
  ctx.lineWidth = 1.5;
  ctx.strokeRect(px + 2, py + 2, Math.max(1, w - 4), Math.max(1, h - 4));

  const tag = 'PIN';
  ctx.font = '700 8px ui-monospace, SFMono-Regular, Menlo, monospace';
  const pillW = Math.min(Math.max(12, w - 4), Math.ceil(ctx.measureText(tag).width) + 6);
  const pillH = 12;
  const pillX = px + 2;
  const pillY = py + 2;

  ctx.fillStyle = 'rgba(12, 74, 110, 0.92)';
  ctx.strokeStyle = '#38bdf8';
  ctx.lineWidth = 1;
  ctx.fillRect(pillX, pillY, pillW, pillH);
  ctx.strokeRect(pillX, pillY, pillW, pillH);

  ctx.fillStyle = '#e0f2fe';
  ctx.textAlign = 'center';
  ctx.textBaseline = 'middle';
  ctx.fillText(tag, pillX + pillW / 2, pillY + pillH / 2 + 0.5, Math.max(1, pillW - 3));
  ctx.restore();
}

function drawFacilities(
  ctx: CanvasRenderingContext2D,
  nodes: FacilityNode[],
  ioLines: IOLineConfig,
  catalog: Catalog,
  facilityMap: Map<string, FacilityType>,
  overlay: RenderOverlayState,
  lang: Language,
  imageCache?: FacilityImageCache,
  diagnostics?: LayoutDiagnostics,
): void {
  const { constants } = catalog;
  const activeBusIds =
    ioLines.region === 'wolong' && diagnostics ? new Set(diagnostics.activeBusNodeIds) : null;
  const nodeIssuesMap = buildNodeIssuesMap(diagnostics);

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
    const img = imageCache?.getLoadedImage(n.typeId) ?? null;
    const showLabelBar = w >= CELL_SIZE * 2 && h >= CELL_SIZE * 2;
    const labelBarH = img && showLabelBar ? 14 : 0;

    if (img) {
      // Dark chassis with subtle facility-color tint lets transparent artwork pop clearly
      ctx.fillStyle = 'rgba(26, 29, 38, 0.9)';
      ctx.fillRect(px, py, w, h);
      ctx.fillStyle = rgba(rgb, 0.22);
      ctx.fillRect(px, py, w, h);

      const pad = w <= CELL_SIZE || h <= CELL_SIZE ? 2 : 5;
      drawFacilityArtwork(ctx, img, px, py, w, h, pad, pad, pad + labelBarH);
    } else {
      ctx.fillStyle = rgba(rgb, 0.7);
      ctx.fillRect(px, py, w, h);
    }

    ctx.strokeStyle = selected ? '#ffffff' : rgba(rgb, 1);
    ctx.lineWidth = selected ? 2.5 : 1.5;
    ctx.strokeRect(px, py, w, h);

    // Depot Bus connectivity indicator in Wolong mode
    if (
      activeBusIds &&
      (n.typeId === constants.depotBusPortId || n.typeId === constants.depotBusSectionId)
    ) {
      const isBusActive = activeBusIds.has(n.id);
      ctx.save();
      if (!isBusActive) ctx.setLineDash([5, 3]);
      ctx.strokeStyle = isBusActive ? 'rgba(52, 211, 153, 0.92)' : 'rgba(251, 191, 36, 0.92)';
      ctx.lineWidth = 2;
      ctx.strokeRect(px + 2, py + 2, w - 4, h - 4);
      ctx.restore();
    }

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

    // Underground Conduit diamond socket at center (drag Inlet -> Outlet to link)
    const isConduitIn = isConduitInletType(n.typeId, constants);
    const isConduitOut = isConduitOutletType(n.typeId, constants);
    if (isConduitIn || isConduitOut) {
      const { cx, cy } = getConduitSocketCenter(n);
      const sx = cx * CELL_SIZE;
      const sy = cy * CELL_SIZE;
      const r = CELL_SIZE * 0.38;
      const hovered =
        overlay.hoveredPort?.nodeId === n.id && overlay.hoveredPort.kind === 'conduit';
      const dimmed = Boolean(
        connecting && (connecting.kind !== 'conduit' || connecting.isOutput === isConduitIn),
      );
      const alphaFill = dimmed ? 0.16 : hovered ? 0.92 : 0.62;
      const alphaStroke = dimmed ? 0.3 : 1;

      ctx.save();
      ctx.beginPath();
      ctx.moveTo(sx, sy - r);
      ctx.lineTo(sx + r, sy);
      ctx.lineTo(sx, sy + r);
      ctx.lineTo(sx - r, sy);
      ctx.closePath();
      ctx.fillStyle = isConduitIn
        ? `rgba(167, 139, 250, ${alphaFill})`
        : `rgba(56, 189, 248, ${alphaFill})`;
      ctx.strokeStyle = isConduitIn
        ? `rgba(196, 181, 253, ${alphaStroke})`
        : `rgba(125, 211, 252, ${alphaStroke})`;
      ctx.lineWidth = hovered ? 2.2 : 1.5;
      ctx.fill();
      ctx.stroke();

      ctx.fillStyle = `rgba(255, 255, 255, ${dimmed ? 0.35 : 0.95})`;
      ctx.font = '700 8px system-ui, sans-serif';
      ctx.textAlign = 'center';
      ctx.textBaseline = 'middle';
      ctx.fillText('UG', sx, sy + 0.5);
      ctx.restore();
    }

    // Label (compact bottom caption bar over loaded artwork; centered text on fallback boxes)
    const label = getFacilityNameById(n.typeId, lang, facilityMap, catalog.locales);
    if (img) {
      if (showLabelBar) {
        ctx.fillStyle = 'rgba(15, 18, 24, 0.78)';
        ctx.fillRect(px + 1, py + h - labelBarH - 1, w - 2, labelBarH);
        ctx.fillStyle = '#f1f5f9';
        ctx.font = '600 9.5px system-ui, sans-serif';
        ctx.textAlign = 'center';
        ctx.textBaseline = 'middle';
        ctx.fillText(label, px + w / 2, py + h - labelBarH / 2 - 0.5, w - 6);
      }
    } else if (w >= CELL_SIZE * 2) {
      ctx.fillStyle = '#ffffff';
      ctx.font = '600 10px system-ui, sans-serif';
      ctx.textAlign = 'center';
      ctx.textBaseline = 'middle';
      const labelY = isConduitIn || isConduitOut ? py + Math.min(11, h * 0.22) : py + h / 2;
      ctx.fillText(label, px + w / 2, labelY, w - 6);
    }

    if (n.pinned) {
      drawPinnedIndicator(ctx, px, py, w, h);
    }

    const nodeIssues = nodeIssuesMap.get(n.id);
    if (nodeIssues && nodeIssues.length > 0) {
      drawNodeDiagnostics(ctx, px, py, w, h, nodeIssues);
    }
  }
}

function drawArrowHead(
  ctx: CanvasRenderingContext2D,
  tipX: number,
  tipY: number,
  angle: number,
  size: number,
  fillStyle: string,
): void {
  ctx.save();
  ctx.translate(tipX, tipY);
  ctx.rotate(angle);
  ctx.fillStyle = fillStyle;
  ctx.beginPath();
  ctx.moveTo(0, 0);
  ctx.lineTo(-size, -size * 0.58);
  ctx.lineTo(-size * 0.72, 0);
  ctx.lineTo(-size, size * 0.58);
  ctx.closePath();
  ctx.fill();
  ctx.restore();
}

function drawConnections(
  ctx: CanvasRenderingContext2D,
  _nodes: FacilityNode[],
  nodeById: Map<number, FacilityNode>,
  state: SessionState,
  catalog: Catalog,
  facilityMap: Map<string, FacilityType>,
  showRouteStatus: boolean,
  diagnostics?: LayoutDiagnostics,
): void {
  const { constants } = catalog;
  const invalidConduitNets = getInvalidConduitNetSet(diagnostics);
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

    if (net.transport === 'conduit') {
      const dxCells = b.x + getNodeWidth(b) / 2 - (a.x + getNodeWidth(a) / 2);
      const dyCells = b.y + getNodeHeight(b) / 2 - (a.y + getNodeHeight(a) / 2);
      const dist = Math.hypot(dxCells, dyCells);
      const validLink =
        success && !invalidConduitNets.has(i) && dist <= constants.udPipeMaxDistance + 1e-6;

      ctx.save();
      ctx.setLineDash([7, 5]);
      ctx.strokeStyle = validLink ? 'rgba(167, 139, 250, 0.92)' : 'rgba(255, 70, 70, 0.92)';
      ctx.lineWidth = validLink ? 2.4 : 3;
      ctx.beginPath();
      ctx.moveTo(sx, sy);
      ctx.lineTo(ex, ey);
      ctx.stroke();
      ctx.restore();

      const dx = ex - sx;
      const dy = ey - sy;
      const len = Math.hypot(dx, dy);
      const arrowColor = validLink ? 'rgba(196, 181, 253, 0.95)' : 'rgba(255, 100, 100, 0.95)';
      if (len >= 48) {
        drawArrowHead(ctx, sx + dx * 0.72, sy + dy * 0.72, Math.atan2(dy, dx), 8.5, arrowColor);
      } else if (len >= 20) {
        const t = (len - 10) / len;
        drawArrowHead(ctx, sx + dx * t, sy + dy * t, Math.atan2(dy, dx), 7, arrowColor);
      }

      const mx = (sx + ex) / 2;
      const my = (sy + ey) / 2;
      const badgeText = `UG ${Math.round(dist)}m`;
      ctx.save();
      ctx.font = '600 9px system-ui, sans-serif';
      const tw = ctx.measureText(badgeText).width + 8;
      ctx.fillStyle = validLink ? 'rgba(28, 25, 45, 0.9)' : 'rgba(65, 18, 22, 0.92)';
      ctx.strokeStyle = validLink ? 'rgba(167, 139, 250, 0.85)' : 'rgba(255, 80, 80, 0.9)';
      ctx.lineWidth = 1;
      ctx.fillRect(mx - tw / 2, my - 7, tw, 14);
      ctx.strokeRect(mx - tw / 2, my - 7, tw, 14);
      ctx.fillStyle = validLink ? '#ddd6fe' : '#fecaca';
      ctx.textAlign = 'center';
      ctx.textBaseline = 'middle';
      ctx.fillText(badgeText, mx, my + 0.5);
      ctx.restore();
      continue;
    }

    if (success) {
      const hasRoutedPath = Boolean(showRouteStatus && routed?.success && routed.path.length >= 2);
      ctx.strokeStyle =
        net.transport === 'pipe'
          ? hasRoutedPath
            ? 'rgba(56, 200, 255, 0.34)'
            : 'rgba(56, 200, 255, 0.52)'
          : hasRoutedPath
            ? 'rgba(255, 255, 110, 0.28)'
            : 'rgba(255, 255, 110, 0.44)';
      ctx.lineWidth = 1.25;
      ctx.beginPath();
      ctx.moveTo(sx, sy);
      ctx.lineTo(ex, ey);
      ctx.stroke();

      if (!hasRoutedPath) {
        const dx = ex - sx;
        const dy = ey - sy;
        const len = Math.hypot(dx, dy);
        if (len >= 12) {
          const arrowSize = 7.5;
          const tipOffset = arrowSize * 0.35;
          const ux = dx / len;
          const uy = dy / len;
          drawArrowHead(
            ctx,
            sx + dx * 0.5 + ux * tipOffset,
            sy + dy * 0.5 + uy * tipOffset,
            Math.atan2(dy, dx),
            arrowSize,
            net.transport === 'pipe' ? 'rgba(80, 215, 255, 0.92)' : 'rgba(255, 245, 130, 0.88)',
          );
        }
      }
    } else {
      ctx.save();
      ctx.setLineDash([6, 4]);
      ctx.strokeStyle = 'rgba(248, 113, 113, 0.92)';
      ctx.lineWidth = 2.8;
      ctx.beginPath();
      ctx.moveTo(sx, sy);
      ctx.lineTo(sx, ey);
      ctx.lineTo(ex, ey);
      ctx.stroke();
      ctx.setLineDash([]);

      const vertLen = Math.abs(ey - sy);
      const horizLen = Math.abs(ex - sx);
      if (vertLen >= horizLen && vertLen >= 14) {
        const dirY = ey >= sy ? 1 : -1;
        drawArrowHead(
          ctx,
          sx,
          (sy + ey) / 2 + dirY * 2.8,
          Math.atan2(dirY, 0),
          8,
          'rgba(248, 113, 113, 0.95)',
        );
      } else if (horizLen >= 14) {
        const dirX = ex >= sx ? 1 : -1;
        drawArrowHead(
          ctx,
          (sx + ex) / 2 + dirX * 2.8,
          ey,
          Math.atan2(0, dirX),
          8,
          'rgba(248, 113, 113, 0.95)',
        );
      }

      ctx.fillStyle = '#ef4444';
      ctx.beginPath();
      ctx.arc(sx, sy, 3.5, 0, Math.PI * 2);
      ctx.arc(ex, ey, 3.5, 0, Math.PI * 2);
      ctx.fill();

      // Corner marker highlighting unrouted net failure
      const mx = sx;
      const my = ey;
      ctx.fillStyle = 'rgba(127, 29, 29, 0.95)';
      ctx.strokeStyle = 'rgba(248, 113, 113, 0.95)';
      ctx.lineWidth = 1.2;
      ctx.beginPath();
      ctx.arc(mx, my, 6.5, 0, Math.PI * 2);
      ctx.fill();
      ctx.stroke();
      ctx.fillStyle = '#fee2e2';
      ctx.font = '700 9px system-ui, sans-serif';
      ctx.textAlign = 'center';
      ctx.textBaseline = 'middle';
      ctx.fillText('×', mx, my + 0.5);
      ctx.restore();
    }
  }
}

function drawConnectingPreview(
  ctx: CanvasRenderingContext2D,
  nodeById: Map<number, FacilityNode>,
  catalog: Catalog,
  facilityMap: Map<string, FacilityType>,
  overlay: RenderOverlayState,
): void {
  // Live wire preview while dragging from a port or underground conduit socket
  if (!overlay.connectingFrom || !overlay.pointerGrid) return;
  const srcNode = nodeById.get(overlay.connectingFrom.nodeId);
  if (!srcNode) return;

  const { constants } = catalog;
  let start: { cx: number; cy: number } | null = null;
  if (overlay.connectingFrom.kind === 'conduit') {
    start = getConduitSocketCenter(srcNode);
  } else {
    const ports = overlay.connectingFrom.isOutput
      ? getWorldOutputsForNode(srcNode, facilityMap)
      : getWorldInputsForNode(srcNode, facilityMap);
    const port = ports[overlay.connectingFrom.portIdx];
    if (port) {
      start = getPortCenter(srcNode, port, constants);
    }
  }
  if (!start) return;

  const x1 = start.cx * CELL_SIZE;
  const y1 = start.cy * CELL_SIZE;
  const x2 = overlay.pointerGrid.gx * CELL_SIZE;
  const y2 = overlay.pointerGrid.gy * CELL_SIZE;

  const color =
    overlay.connectingFrom.kind === 'conduit'
      ? 'rgba(196, 181, 253, 0.98)'
      : overlay.connectingFrom.kind === 'pipe'
        ? 'rgba(40, 210, 255, 0.98)'
        : 'rgba(170, 255, 110, 0.96)';

  ctx.save();
  if (overlay.connectingFrom.kind === 'conduit') {
    ctx.setLineDash([6, 4]);
    ctx.lineWidth = 2.2;
  } else {
    ctx.lineWidth = 2;
  }
  ctx.strokeStyle = color;
  ctx.beginPath();
  ctx.moveTo(x1, y1);
  ctx.lineTo(x2, y2);
  ctx.stroke();
  ctx.restore();

  const dx = x2 - x1;
  const dy = y2 - y1;
  const len = Math.hypot(dx, dy);
  if (len >= 12) {
    if (overlay.connectingFrom.isOutput) {
      const angle = Math.atan2(dy, dx);
      drawArrowHead(ctx, x2, y2, angle, 9.5, color);
      if (len >= 84) {
        drawArrowHead(ctx, x1 + dx * 0.5, y1 + dy * 0.5, angle, 7.5, color);
      }
    } else {
      const reverseAngle = Math.atan2(-dy, -dx);
      drawArrowHead(ctx, x1 + dx * 0.5, y1 + dy * 0.5, reverseAngle, 8.5, color);
      if (len >= 42) {
        const ux = dx / len;
        const uy = dy / len;
        drawArrowHead(ctx, x1 + ux * 14, y1 + uy * 14, reverseAngle, 8, color);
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
      if (!rNet.success || rNet.transport === 'conduit' || rNet.path.length < 2) continue;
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

      const arrowColor = isPipeLayer ? 'rgba(224, 247, 255, 0.96)' : 'rgba(235, 255, 245, 0.92)';
      const arrowSize = isPipeLayer ? 5.4 : 6.2;
      if (rNet.path.length === 2) {
        const dx = rNet.path[1][0] - rNet.path[0][0];
        const dy = rNet.path[1][1] - rNet.path[0][1];
        if (dx !== 0 || dy !== 0) {
          const mx = ((rNet.path[0][0] + rNet.path[1][0]) / 2 + 0.5) * CELL_SIZE;
          const my = ((rNet.path[0][1] + rNet.path[1][1]) / 2 + 0.5) * CELL_SIZE;
          drawArrowHead(ctx, mx, my, Math.atan2(dy, dx), arrowSize, arrowColor);
        }
      } else {
        const step = isPipeLayer ? 3 : 2;
        for (let i = 1; i <= rNet.path.length - 2; i += step) {
          const dx = rNet.path[i + 1][0] - rNet.path[i][0];
          const dy = rNet.path[i + 1][1] - rNet.path[i][1];
          if (dx === 0 && dy === 0) continue;
          const cx = (rNet.path[i][0] + 0.5) * CELL_SIZE + dx * 2;
          const cy = (rNet.path[i][1] + 0.5) * CELL_SIZE + dy * 2;
          drawArrowHead(ctx, cx, cy, Math.atan2(dy, dx), arrowSize, arrowColor);
        }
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
  imageCache?: FacilityImageCache,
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

  const img = imageCache?.getLoadedImage(preview.typeId) ?? null;
  if (img) {
    ctx.save();
    ctx.globalAlpha = 0.78;
    const pad = w <= CELL_SIZE || h <= CELL_SIZE ? 2 : 5;
    drawFacilityArtwork(ctx, img, px, py, w, h, pad, pad, pad);
    ctx.restore();
  }

  ctx.strokeStyle = rgba(rgb, 0.95);
  ctx.lineWidth = 2.2;
  ctx.strokeRect(px, py, w, h);
}

function drawHoveredPortTooltip(
  ctx: CanvasRenderingContext2D,
  canvasWidth: number,
  canvasHeight: number,
  camera: Camera2D,
  nodeById: Map<number, FacilityNode>,
  catalog: Catalog,
  facilityMap: Map<string, FacilityType>,
  hoveredPort: PortHit,
  lang: Language,
): void {
  const node = nodeById.get(hoveredPort.nodeId);
  if (!node) return;

  let center: { cx: number; cy: number } | null = null;
  if (hoveredPort.kind === 'conduit') {
    center = getConduitSocketCenter(node);
  } else {
    const ports = hoveredPort.isOutput
      ? getWorldOutputsForNode(node, facilityMap)
      : getWorldInputsForNode(node, facilityMap);
    const port = ports[hoveredPort.portIdx];
    if (port) {
      center = getPortCenter(node, port, catalog.constants);
    }
  }
  if (!center) return;

  const t = UI_MESSAGES[lang];
  const { title, desc, fillStyle, strokeStyle, shape } = (() => {
    if (hoveredPort.kind === 'conduit') {
      return hoveredPort.isOutput
        ? {
            shape: 'diamond' as const,
            title: t.portLegendConduitIn,
            desc: t.portLegendConduitInDesc,
            fillStyle: 'rgba(167, 139, 250, 0.9)',
            strokeStyle: 'rgba(196, 181, 253, 1)',
          }
        : {
            shape: 'diamond' as const,
            title: t.portLegendConduitOut,
            desc: t.portLegendConduitOutDesc,
            fillStyle: 'rgba(56, 189, 248, 0.9)',
            strokeStyle: 'rgba(125, 211, 252, 1)',
          };
    }
    if (hoveredPort.kind === 'pipe') {
      return hoveredPort.isOutput
        ? {
            shape: 'circle' as const,
            title: t.portLegendPipeOut,
            desc: t.portLegendPipeOutDesc,
            fillStyle: 'rgba(59, 130, 246, 0.9)',
            strokeStyle: 'rgba(96, 165, 250, 1)',
          }
        : {
            shape: 'circle' as const,
            title: t.portLegendPipeIn,
            desc: t.portLegendPipeInDesc,
            fillStyle: 'rgba(34, 211, 238, 0.9)',
            strokeStyle: 'rgba(103, 232, 249, 1)',
          };
    }
    return hoveredPort.isOutput
      ? {
          shape: 'square' as const,
          title: t.portLegendBeltOut,
          desc: t.portLegendBeltOutDesc,
          fillStyle: 'rgba(220, 80, 80, 0.9)',
          strokeStyle: 'rgba(255, 70, 70, 1)',
        }
      : {
          shape: 'square' as const,
          title: t.portLegendBeltIn,
          desc: t.portLegendBeltInDesc,
          fillStyle: 'rgba(80, 220, 80, 0.9)',
          strokeStyle: 'rgba(60, 255, 60, 1)',
        };
  })();

  const sx = (center.cx * CELL_SIZE - camera.targetX) * camera.zoom + canvasWidth / 2;
  const sy = (center.cy * CELL_SIZE - camera.targetY) * camera.zoom + canvasHeight / 2;
  const facName = getFacilityNameById(node.typeId, lang, facilityMap, catalog.locales);
  const labelText = `${title} · ${desc}`;
  const subText = facName;

  ctx.save();
  ctx.font = '600 11px system-ui, -apple-system, sans-serif';
  const mainW = ctx.measureText(labelText).width;
  ctx.font = '500 10px system-ui, -apple-system, sans-serif';
  const subW = ctx.measureText(subText).width;

  const padX = 9;
  const swatchW = 10;
  const gap = 7;
  const pillW = Math.ceil(padX * 2 + swatchW + gap + Math.max(mainW, subW));
  const pillH = 36;
  const margin = 8;

  let pillX = Math.round(sx - pillW / 2);
  pillX = Math.max(margin, Math.min(canvasWidth - pillW - margin, pillX));
  let pillY = Math.round(sy - pillH - 14);
  if (pillY < margin) {
    pillY = Math.min(canvasHeight - pillH - margin, Math.round(sy + 14));
  }

  ctx.fillStyle = 'rgba(20, 23, 30, 0.94)';
  ctx.strokeStyle = 'rgba(148, 163, 184, 0.45)';
  ctx.lineWidth = 1;
  ctx.beginPath();
  ctx.roundRect(pillX, pillY, pillW, pillH, 6);
  ctx.fill();
  ctx.stroke();

  const iconCx = pillX + padX + swatchW / 2;
  const iconCy = pillY + pillH / 2;
  ctx.fillStyle = fillStyle;
  ctx.strokeStyle = strokeStyle;
  ctx.lineWidth = 1.25;
  if (shape === 'circle') {
    ctx.beginPath();
    ctx.arc(iconCx, iconCy, 4.5, 0, Math.PI * 2);
    ctx.fill();
    ctx.stroke();
  } else if (shape === 'diamond') {
    const r = 5;
    ctx.beginPath();
    ctx.moveTo(iconCx, iconCy - r);
    ctx.lineTo(iconCx + r, iconCy);
    ctx.lineTo(iconCx, iconCy + r);
    ctx.lineTo(iconCx - r, iconCy);
    ctx.closePath();
    ctx.fill();
    ctx.stroke();
  } else {
    ctx.fillRect(iconCx - 4.5, iconCy - 4.5, 9, 9);
    ctx.strokeRect(iconCx - 4.5, iconCy - 4.5, 9, 9);
  }

  const textX = pillX + padX + swatchW + gap;
  ctx.textAlign = 'left';
  ctx.textBaseline = 'middle';
  ctx.fillStyle = '#f1f5f9';
  ctx.font = '600 11px system-ui, -apple-system, sans-serif';
  ctx.fillText(labelText, textX, pillY + 12);
  ctx.fillStyle = '#94a3b8';
  ctx.font = '500 10px system-ui, -apple-system, sans-serif';
  ctx.fillText(subText, textX, pillY + 25);
  ctx.restore();
}
