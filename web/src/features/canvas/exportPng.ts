import {
  getNodeHeight,
  getNodeWidth,
  UI_MESSAGES,
  type Catalog,
  type FacilityType,
  type Language,
  type SessionState,
} from '@/domain';
import { FacilityImageCache } from './facilityImages';
import { renderFactoryCanvas, type RenderOverlayState } from './renderer';
import { CELL_SIZE } from './viewportGeometry';

const EXPORT_SCALE = 2;
const EXPORT_PADDING_CELLS = 2.5;
const FOOTER_HEIGHT_PX = 34;

const EMPTY_OVERLAY: RenderOverlayState = {
  selectedNodeId: null,
  hoveredPort: null,
  connectingFrom: null,
  pointerGrid: null,
  dragPreview: null,
  dragOverride: null,
};

/**
 * Renders the current layout onto an offscreen HiDPI canvas (including exterior
 * Wolong extractors, routes, facility PNG artwork, and a compact metadata footer)
 * and downloads it as a PNG file.
 */
export async function exportLayoutToPng(
  session: SessionState,
  catalog: Catalog,
  lang: Language,
): Promise<string | null> {
  const facilityMap = new Map<string, FacilityType>();
  for (const ft of catalog.facilities) facilityMap.set(ft.id, ft);

  let minX = 0;
  let minY = 0;
  let maxX = Math.max(1, session.grid.width);
  let maxY = Math.max(1, session.grid.height);
  for (const n of session.nodes) {
    minX = Math.min(minX, n.x);
    minY = Math.min(minY, n.y);
    maxX = Math.max(maxX, n.x + getNodeWidth(n));
    maxY = Math.max(maxY, n.y + getNodeHeight(n));
  }

  const worldWidth = (maxX - minX + EXPORT_PADDING_CELLS * 2) * CELL_SIZE;
  const worldHeight = (maxY - minY + EXPORT_PADDING_CELLS * 2) * CELL_SIZE;
  const cssWidth = Math.max(480, Math.ceil(worldWidth));
  const cssHeight = Math.max(320, Math.ceil(worldHeight) + FOOTER_HEIGHT_PX);
  const canvasAreaHeight = cssHeight - FOOTER_HEIGHT_PX;

  const imageCache = new FacilityImageCache();
  await imageCache.preload(session.nodes.map((n) => n.typeId));

  const canvas = document.createElement('canvas');
  canvas.width = cssWidth * EXPORT_SCALE;
  canvas.height = cssHeight * EXPORT_SCALE;
  const ctx = canvas.getContext('2d');
  if (!ctx) {
    imageCache.dispose();
    return null;
  }

  ctx.setTransform(EXPORT_SCALE, 0, 0, EXPORT_SCALE, 0, 0);

  const camera = {
    targetX: ((minX + maxX) / 2) * CELL_SIZE,
    targetY: ((minY + maxY) / 2) * CELL_SIZE,
    zoom: 1,
  };

  renderFactoryCanvas(
    ctx,
    cssWidth,
    canvasAreaHeight,
    camera,
    session,
    catalog,
    facilityMap,
    EMPTY_OVERLAY,
    lang,
    imageCache,
  );

  // Compact footer with blueprint metadata
  const t = UI_MESSAGES[lang];
  const regionLabel =
    session.ioLines.region === 'wolong' ? t.regionWolongLabel : t.regionValleyLabel;
  const statusText = session.stats.isValid ? t.statusSuccess : t.statusFail;
  const footerText = `${t.appTitle}  ·  ${regionLabel}  ·  ${session.grid.width}x${session.grid.height}  ·  ${session.nodes.length} / ${session.nets.length}  ·  ${statusText}`;

  ctx.fillStyle = '#1f222a';
  ctx.fillRect(0, canvasAreaHeight, cssWidth, FOOTER_HEIGHT_PX);
  ctx.strokeStyle = '#353b4a';
  ctx.lineWidth = 1;
  ctx.beginPath();
  ctx.moveTo(0, canvasAreaHeight + 0.5);
  ctx.lineTo(cssWidth, canvasAreaHeight + 0.5);
  ctx.stroke();

  ctx.fillStyle = '#c8d0e0';
  ctx.font = '600 12px system-ui, -apple-system, Segoe UI, sans-serif';
  ctx.textBaseline = 'middle';
  ctx.fillText(footerText, 14, canvasAreaHeight + FOOTER_HEIGHT_PX / 2);

  imageCache.dispose();

  const blob = await new Promise<Blob | null>((resolve) => canvas.toBlob(resolve, 'image/png'));
  if (!blob) return null;

  const filename = `endfield-layout-${session.grid.width}x${session.grid.height}.png`;
  const url = URL.createObjectURL(blob);
  const link = document.createElement('a');
  link.href = url;
  link.download = filename;
  document.body.appendChild(link);
  link.click();
  link.remove();
  URL.revokeObjectURL(url);
  return filename;
}
