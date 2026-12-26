import {
  useCallback,
  useEffect,
  useMemo,
  useRef,
  useState,
  type DragEvent,
  type PointerEvent,
  type WheelEvent,
} from 'react';
import {
  applyLiveFrameToState,
  buildNodeIssuesMap,
  getFacilityNameById,
  isSevereNodeIssue,
  summarizeLayoutIssues,
  UI_MESSAGES,
  type Catalog,
  type FacilityType,
  type Language,
  type LiveFrame,
  type NodeIssueKind,
  type SessionState,
} from '@/domain';
import {
  computeFitCamera,
  hitTestConduitSocket,
  hitTestPort,
  hitTestTopmost,
  screenToGrid,
  screenToWorld,
  type Camera2D,
  type PortHit,
} from './viewportGeometry';
import { FacilityImageCache } from './facilityImages';
import { renderFactoryCanvas, type RenderOverlayState } from './renderer';

export interface FactoryCanvasProps {
  lang: Language;
  catalog: Catalog;
  session: SessionState;
  /** Increment to trigger an automatic fit-to-grid camera reset (e.g., on JSON import). */
  fitTrigger: number;
  /** Subscribe to high-frequency live SA pose frames without React re-renders. */
  subscribeLiveFrame: (listener: (frame: LiveFrame) => void) => () => void;
  draggingFacilityType: string | null;
  selectedNodeId: number | null;
  isRefining?: boolean;
  onSelectNode: (nodeId: number | null) => void;
  onAddFacility: (typeId: string, gx: number, gy: number) => void;
  onMoveFacility: (nodeId: number, gx: number, gy: number) => void;
  onRotateFacility: (nodeId: number) => void;
  onRemoveFacility: (nodeId: number) => void;
  onTogglePinFacility: (nodeId: number, pinned: boolean) => void;
  onAddConnection: (srcNodeId: number, srcPortIdx: number, dstNodeId: number, dstPortIdx: number) => void;
  onRemoveConnectionsOnPort: (nodeId: number, portIdx: number, isOutput: boolean) => void;
  onAddConduitLink: (inletNodeId: number, outletNodeId: number) => void;
  onRemoveConduitLinksForNode: (nodeId: number) => void;
  onClearPaletteDrag: () => void;
  /** Checks whether client coordinates lie over the sidebar drop-to-delete area. */
  isOverDeleteZone?: (clientX: number, clientY: number) => boolean;
}

export function FactoryCanvas({
  lang,
  catalog,
  session,
  fitTrigger,
  subscribeLiveFrame,
  draggingFacilityType,
  selectedNodeId,
  isRefining = false,
  onSelectNode,
  onAddFacility,
  onMoveFacility,
  onRotateFacility,
  onRemoveFacility,
  onTogglePinFacility,
  onAddConnection,
  onRemoveConnectionsOnPort,
  onAddConduitLink,
  onRemoveConduitLinksForNode,
  onClearPaletteDrag,
  isOverDeleteZone,
}: FactoryCanvasProps) {
  const containerRef = useRef<HTMLDivElement | null>(null);
  const canvasRef = useRef<HTMLCanvasElement | null>(null);

  const facilityMap = useMemo(() => {
    const map = new Map<string, FacilityType>();
    for (const ft of catalog.facilities) map.set(ft.id, ft);
    return map;
  }, [catalog]);

  const imageCache = useMemo(() => new FacilityImageCache(), []);
  const nodeIssuesMap = useMemo(
    () =>
      session.stats.isOptimizing
        ? new Map<number, NodeIssueKind[]>()
        : buildNodeIssuesMap(session.diagnostics),
    [session.diagnostics, session.stats.isOptimizing],
  );
  const issueSummaries = useMemo(
    () => (session.stats.isOptimizing ? [] : summarizeLayoutIssues(session)),
    [session],
  );
  const [hoveredIssueNodeId, setHoveredIssueNodeId] = useState<number | null>(null);
  const [legendExpanded, setLegendExpanded] = useState(true);
  const hoveredIssueNodeIdRef = useRef<number | null>(null);
  const nodeIssuesMapRef = useRef(nodeIssuesMap);
  const issueCycleIdxRef = useRef<Record<string, number>>({});

  // Mutable refs keep 60 FPS canvas interaction & live SA updates completely free of React re-renders
  const sessionRef = useRef<SessionState>(session);
  const langRef = useRef<Language>(lang);
  const isRefiningRef = useRef<boolean>(isRefining);
  const cameraRef = useRef<Camera2D>({ targetX: 0, targetY: 0, zoom: 1 });
  const cameraInitializedRef = useRef(false);
  const sizeRef = useRef<{ width: number; height: number }>({ width: 0, height: 0 });
  const rafRef = useRef<number | null>(null);

  const overlayRef = useRef<RenderOverlayState>({
    selectedNodeId,
    hoveredPort: null,
    connectingFrom: null,
    pointerGrid: null,
    dragPreview: null,
    dragOverride: null,
  });

  const dragStateRef = useRef<{
    mode: 'none' | 'pan' | 'moveNode' | 'connect';
    button: number;
    startClientX: number;
    startClientY: number;
    lastClientX: number;
    lastClientY: number;
    moved: boolean;
    nodeId: number;
    offsetGx: number;
    offsetGy: number;
    lastSentGx: number;
    lastSentGy: number;
  }>({
    mode: 'none',
    button: -1,
    startClientX: 0,
    startClientY: 0,
    lastClientX: 0,
    lastClientY: 0,
    moved: false,
    nodeId: -1,
    offsetGx: 0,
    offsetGy: 0,
    lastSentGx: 0,
    lastSentGy: 0,
  });

  const scheduleRender = useCallback(() => {
    if (rafRef.current !== null) return;
    rafRef.current = window.requestAnimationFrame(() => {
      rafRef.current = null;
      const canvas = canvasRef.current;
      if (!canvas) return;
      const ctx = canvas.getContext('2d');
      if (!ctx) return;
      const dpr = window.devicePixelRatio || 1;
      const { width, height } = sizeRef.current;
      ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
      renderFactoryCanvas(
        ctx,
        width,
        height,
        cameraRef.current,
        sessionRef.current,
        catalog,
        facilityMap,
        overlayRef.current,
        langRef.current,
        imageCache,
      );
    });
  }, [catalog, facilityMap, imageCache]);

  const fitCamera = useCallback(() => {
    const { width, height } = sizeRef.current;
    const { grid } = sessionRef.current;
    cameraRef.current = computeFitCamera(grid.width, grid.height, width, height);
    scheduleRender();
  }, [scheduleRender]);

  // Keep refs synchronized with prop updates
  useEffect(() => {
    sessionRef.current = session;
    if (!cameraInitializedRef.current && sizeRef.current.width > 0) {
      cameraInitializedRef.current = true;
      fitCamera();
    } else {
      scheduleRender();
    }
  }, [session, fitCamera, scheduleRender]);

  useEffect(() => {
    nodeIssuesMapRef.current = nodeIssuesMap;
    if (hoveredIssueNodeIdRef.current !== null && !nodeIssuesMap.has(hoveredIssueNodeIdRef.current)) {
      hoveredIssueNodeIdRef.current = null;
    }
  }, [nodeIssuesMap]);

  useEffect(() => {
    overlayRef.current.selectedNodeId = selectedNodeId;
    scheduleRender();
  }, [selectedNodeId, scheduleRender]);

  useEffect(() => {
    langRef.current = lang;
    scheduleRender();
  }, [lang, scheduleRender]);

  useEffect(() => {
    isRefiningRef.current = isRefining;
    if (isRefining) {
      overlayRef.current.connectingFrom = null;
      overlayRef.current.dragOverride = null;
      overlayRef.current.dragPreview = null;
      overlayRef.current.pointerGrid = null;
      dragStateRef.current.mode = 'none';
      scheduleRender();
    }
  }, [isRefining, scheduleRender]);

  // Repaint canvas automatically as facility PNG artwork finishes decoding
  useEffect(() => {
    return imageCache.subscribe(scheduleRender);
  }, [imageCache, scheduleRender]);

  useEffect(() => {
    if (fitTrigger > 0) {
      fitCamera();
    }
  }, [fitTrigger, fitCamera]);

  // Direct canvas live-frame subscription (bypasses React reconciliation during SA)
  useEffect(() => {
    return subscribeLiveFrame((frame) => {
      sessionRef.current = applyLiveFrameToState(sessionRef.current, frame);
      scheduleRender();
    });
  }, [subscribeLiveFrame, scheduleRender]);

  // ResizeObserver for crisp HiDPI canvas sizing
  useEffect(() => {
    const container = containerRef.current;
    const canvas = canvasRef.current;
    if (!container || !canvas) return;

    const resize = () => {
      const rect = container.getBoundingClientRect();
      const width = Math.max(1, Math.floor(rect.width));
      const height = Math.max(1, Math.floor(rect.height));
      const dpr = window.devicePixelRatio || 1;
      sizeRef.current = { width, height };
      canvas.width = Math.floor(width * dpr);
      canvas.height = Math.floor(height * dpr);
      canvas.style.width = `${width}px`;
      canvas.style.height = `${height}px`;
      if (!cameraInitializedRef.current) {
        cameraInitializedRef.current = true;
        cameraRef.current = computeFitCamera(
          sessionRef.current.grid.width,
          sessionRef.current.grid.height,
          width,
          height,
        );
      }
      scheduleRender();
    };

    resize();
    const observer = new ResizeObserver(resize);
    observer.observe(container);
    return () => {
      observer.disconnect();
      if (rafRef.current !== null) {
        window.cancelAnimationFrame(rafRef.current);
        rafRef.current = null;
      }
    };
  }, [scheduleRender]);

  // Keyboard shortcuts (Space to fit view, R to rotate selected, P to pin/unpin selected, Delete/Backspace to remove selected)
  useEffect(() => {
    const onKeyDown = (event: KeyboardEvent) => {
      if (document.querySelector('[role="dialog"]')) {
        return;
      }
      const target = event.target as HTMLElement | null;
      if (
        target &&
        (target.tagName === 'INPUT' || target.tagName === 'TEXTAREA' || target.tagName === 'SELECT')
      ) {
        return;
      }

      if (event.code === 'Space') {
        event.preventDefault();
        fitCamera();
      } else if (isRefiningRef.current) {
        return;
      } else if ((event.key === 'r' || event.key === 'R') && overlayRef.current.selectedNodeId !== null) {
        event.preventDefault();
        onRotateFacility(overlayRef.current.selectedNodeId);
      } else if (
        (event.key === 'p' || event.key === 'P') &&
        !event.ctrlKey &&
        !event.metaKey &&
        !event.altKey &&
        overlayRef.current.selectedNodeId !== null &&
        !sessionRef.current.stats.isOptimizing
      ) {
        const node = sessionRef.current.nodes.find(
          (n) => n.id === overlayRef.current.selectedNodeId,
        );
        if (node) {
          event.preventDefault();
          onTogglePinFacility(node.id, !node.pinned);
        }
      } else if (
        (event.key === 'Delete' || event.key === 'Backspace') &&
        overlayRef.current.selectedNodeId !== null
      ) {
        event.preventDefault();
        const id = overlayRef.current.selectedNodeId;
        onSelectNode(null);
        onRemoveFacility(id);
      }
    };
    window.addEventListener('keydown', onKeyDown);
    return () => window.removeEventListener('keydown', onKeyDown);
  }, [fitCamera, onRemoveFacility, onRotateFacility, onSelectNode, onTogglePinFacility]);

  const getLocalCoords = (clientX: number, clientY: number) => {
    const rect = canvasRef.current!.getBoundingClientRect();
    const sx = clientX - rect.left;
    const sy = clientY - rect.top;
    const { width, height } = sizeRef.current;
    const { gx, gy } = screenToGrid(sx, sy, width, height, cameraRef.current);
    return { sx, sy, gx, gy };
  };

  const handleWheel = (event: WheelEvent<HTMLCanvasElement>) => {
    event.preventDefault();
    const { sx, sy } = getLocalCoords(event.clientX, event.clientY);
    const { width, height } = sizeRef.current;
    const cam = cameraRef.current;

    const before = screenToWorld(sx, sy, width, height, cam);
    const factor = event.deltaY < 0 ? 1.12 : 1 / 1.12;
    cam.zoom = Math.max(0.15, Math.min(8, cam.zoom * factor));
    const after = screenToWorld(sx, sy, width, height, cam);
    cam.targetX += before.x - after.x;
    cam.targetY += before.y - after.y;
    scheduleRender();
  };

  const handlePointerDown = (event: PointerEvent<HTMLCanvasElement>) => {
    const canvas = canvasRef.current;
    if (!canvas) return;
    canvas.setPointerCapture(event.pointerId);

    const { gx, gy } = getLocalCoords(event.clientX, event.clientY);
    const drag = dragStateRef.current;
    drag.button = event.button;
    drag.startClientX = event.clientX;
    drag.startClientY = event.clientY;
    drag.lastClientX = event.clientX;
    drag.lastClientY = event.clientY;
    drag.moved = false;

    if (event.button === 1 || event.button === 2) {
      // Middle or right mouse: pan if dragged, rotate/delete port if right-click tap
      drag.mode = 'pan';
      return;
    }

    if (event.button !== 0) return;

    const hit = hitTestTopmost(sessionRef.current.nodes, gx, gy, facilityMap, catalog.constants);
    if (hit.port && !isRefiningRef.current) {
      drag.mode = 'connect';
      overlayRef.current.connectingFrom = hit.port;
      overlayRef.current.pointerGrid = { gx, gy };
      onSelectNode(hit.port.nodeId);
      scheduleRender();
      return;
    }

    if (hit.nodeId !== null) {
      const node = sessionRef.current.nodes.find((n) => n.id === hit.nodeId);
      if (node) {
        onSelectNode(node.id);
        if (!sessionRef.current.stats.isOptimizing && !isRefiningRef.current) {
          drag.mode = 'moveNode';
          drag.nodeId = node.id;
          drag.offsetGx = gx - node.x;
          drag.offsetGy = gy - node.y;
          drag.lastSentGx = node.x;
          drag.lastSentGy = node.y;
        }
        scheduleRender();
        return;
      }
    }

    onSelectNode(null);
    drag.mode = 'pan';
    scheduleRender();
  };

  const handlePointerMove = (event: PointerEvent<HTMLCanvasElement>) => {
    const { gx, gy } = getLocalCoords(event.clientX, event.clientY);
    const drag = dragStateRef.current;
    const dx = event.clientX - drag.lastClientX;
    const dy = event.clientY - drag.lastClientY;
    drag.lastClientX = event.clientX;
    drag.lastClientY = event.clientY;

    if (
      Math.abs(event.clientX - drag.startClientX) > 4 ||
      Math.abs(event.clientY - drag.startClientY) > 4
    ) {
      drag.moved = true;
    }

    if (drag.mode === 'pan') {
      cameraRef.current.targetX -= dx / cameraRef.current.zoom;
      cameraRef.current.targetY -= dy / cameraRef.current.zoom;
      scheduleRender();
      return;
    }

    if (drag.mode === 'moveNode') {
      const nextX = Math.round(gx - drag.offsetGx);
      const nextY = Math.round(gy - drag.offsetGy);
      overlayRef.current.dragOverride = { nodeId: drag.nodeId, x: nextX, y: nextY };
      if (nextX !== drag.lastSentGx || nextY !== drag.lastSentGy) {
        drag.lastSentGx = nextX;
        drag.lastSentGy = nextY;
        onMoveFacility(drag.nodeId, nextX, nextY);
      }
      scheduleRender();
      return;
    }

    if (drag.mode === 'connect') {
      overlayRef.current.pointerGrid = { gx, gy };
      const from = overlayRef.current.connectingFrom;
      const hit = hitTestTopmost(sessionRef.current.nodes, gx, gy, facilityMap, catalog.constants);
      overlayRef.current.hoveredPort =
        hit.port &&
        from &&
        hit.port.nodeId !== from.nodeId &&
        hit.port.isOutput !== from.isOutput &&
        hit.port.kind === from.kind
          ? hit.port
          : null;
      scheduleRender();
      return;
    }

    // Idle hover highlight on ports and offending diagnostic facilities
    const hit = hitTestTopmost(sessionRef.current.nodes, gx, gy, facilityMap, catalog.constants);
    const nextIssueHover =
      hit.nodeId !== null && nodeIssuesMapRef.current.has(hit.nodeId) ? hit.nodeId : null;
    if (nextIssueHover !== hoveredIssueNodeIdRef.current) {
      hoveredIssueNodeIdRef.current = nextIssueHover;
      setHoveredIssueNodeId(nextIssueHover);
    }
    const prev = overlayRef.current.hoveredPort;
    const next: PortHit | null = hit.port;
    const changed =
      prev?.nodeId !== next?.nodeId ||
      prev?.portIdx !== next?.portIdx ||
      prev?.isOutput !== next?.isOutput;
    if (changed) {
      overlayRef.current.hoveredPort = next;
      scheduleRender();
    }
  };

  const handlePointerUp = (event: PointerEvent<HTMLCanvasElement>) => {
    const canvas = canvasRef.current;
    if (canvas && canvas.hasPointerCapture(event.pointerId)) {
      canvas.releasePointerCapture(event.pointerId);
    }

    const { gx, gy } = getLocalCoords(event.clientX, event.clientY);
    const drag = dragStateRef.current;

    if (drag.button === 2 && !drag.moved) {
      if (!isRefiningRef.current) {
        // Right-click tap: delete port/conduit connections or rotate facility
        const hit = hitTestTopmost(sessionRef.current.nodes, gx, gy, facilityMap, catalog.constants);
        if (hit.port) {
          if (hit.port.kind === 'conduit') {
            onRemoveConduitLinksForNode(hit.port.nodeId);
          } else {
            onRemoveConnectionsOnPort(hit.port.nodeId, hit.port.portIdx, hit.port.isOutput);
          }
        } else if (hit.nodeId !== null) {
          onRotateFacility(hit.nodeId);
        }
      }
    } else if (drag.mode === 'moveNode') {
      const movedNodeId = drag.nodeId;
      overlayRef.current.dragOverride = null;
      if (isOverDeleteZone?.(event.clientX, event.clientY)) {
        onSelectNode(null);
        onRemoveFacility(movedNodeId);
      }
    } else if (drag.mode === 'connect' && overlayRef.current.connectingFrom) {
      const from = overlayRef.current.connectingFrom;
      const targetOutput = !from.isOutput;
      const nodes = sessionRef.current.nodes;
      if (from.kind === 'conduit') {
        let dstNodeId = -1;
        for (let i = nodes.length - 1; i >= 0; i--) {
          const hitSocket = hitTestConduitSocket(nodes[i], gx, gy, catalog.constants, targetOutput);
          if (hitSocket) {
            dstNodeId = hitSocket.nodeId;
            break;
          }
        }
        if (dstNodeId !== -1 && dstNodeId !== from.nodeId) {
          if (from.isOutput) {
            onAddConduitLink(from.nodeId, dstNodeId);
          } else {
            onAddConduitLink(dstNodeId, from.nodeId);
          }
        }
      } else {
        let dstNodeId = -1;
        let dstPortIdx = -1;
        for (let i = nodes.length - 1; i >= 0; i--) {
          const n = nodes[i];
          const portIdx = hitTestPort(n, gx, gy, targetOutput, facilityMap, catalog.constants, from.kind);
          if (portIdx !== -1) {
            dstNodeId = n.id;
            dstPortIdx = portIdx;
            break;
          }
        }
        if (dstNodeId !== -1 && dstNodeId !== from.nodeId) {
          if (from.isOutput) {
            onAddConnection(from.nodeId, from.portIdx, dstNodeId, dstPortIdx);
          } else {
            onAddConnection(dstNodeId, dstPortIdx, from.nodeId, from.portIdx);
          }
        }
      }
      overlayRef.current.connectingFrom = null;
      overlayRef.current.pointerGrid = null;
    }

    drag.mode = 'none';
    drag.button = -1;
    scheduleRender();
  };

  const handleDragOver = (event: DragEvent<HTMLCanvasElement>) => {
    if (isRefiningRef.current) return;
    const typeId = draggingFacilityType || event.dataTransfer.getData('text/plain');
    if (!typeId) return;
    event.preventDefault();
    event.dataTransfer.dropEffect = 'copy';
    const { gx, gy } = getLocalCoords(event.clientX, event.clientY);
    overlayRef.current.dragPreview = {
      typeId,
      gx: Math.round(gx),
      gy: Math.round(gy),
    };
    scheduleRender();
  };

  const handleDragLeave = () => {
    if (overlayRef.current.dragPreview) {
      overlayRef.current.dragPreview = null;
      scheduleRender();
    }
  };

  const handleDrop = (event: DragEvent<HTMLCanvasElement>) => {
    event.preventDefault();
    overlayRef.current.dragPreview = null;
    onClearPaletteDrag();
    if (isRefiningRef.current) {
      scheduleRender();
      return;
    }
    const typeId = event.dataTransfer.getData('text/plain') || draggingFacilityType;
    if (!typeId) {
      scheduleRender();
      return;
    }
    const { gx, gy } = getLocalCoords(event.clientX, event.clientY);
    onAddFacility(typeId, Math.round(gx), Math.round(gy));
    scheduleRender();
  };

  const t = UI_MESSAGES[lang];
  const selectedNode =
    selectedNodeId !== null ? session.nodes.find((n) => n.id === selectedNodeId) ?? null : null;
  const inspectedNodeId =
    hoveredIssueNodeId !== null && nodeIssuesMap.has(hoveredIssueNodeId)
      ? hoveredIssueNodeId
      : selectedNodeId !== null && nodeIssuesMap.has(selectedNodeId)
        ? selectedNodeId
        : null;
  const inspectedNode =
    inspectedNodeId !== null ? session.nodes.find((n) => n.id === inspectedNodeId) ?? null : null;
  const inspectedIssues = inspectedNodeId !== null ? nodeIssuesMap.get(inspectedNodeId) ?? [] : [];
  const totalIssueCount = issueSummaries.reduce((sum, item) => sum + item.count, 0);

  const handleFocusIssueCategory = (kind: string, nodeIds: number[]) => {
    if (nodeIds.length === 0) return;
    const nextIdx = (issueCycleIdxRef.current[kind] ?? 0) % nodeIds.length;
    issueCycleIdxRef.current[kind] = nextIdx + 1;
    onSelectNode(nodeIds[nextIdx]);
  };

  return (
    <div ref={containerRef} className="canvas-viewport">
      <canvas
        ref={canvasRef}
        className="factory-canvas"
        onWheel={handleWheel}
        onPointerDown={handlePointerDown}
        onPointerMove={handlePointerMove}
        onPointerUp={handlePointerUp}
        onPointerLeave={() => {
          if (hoveredIssueNodeIdRef.current !== null) {
            hoveredIssueNodeIdRef.current = null;
            setHoveredIssueNodeId(null);
          }
          if (overlayRef.current.hoveredPort !== null) {
            overlayRef.current.hoveredPort = null;
            scheduleRender();
          }
        }}
        onContextMenu={(e) => e.preventDefault()}
        onDragOver={handleDragOver}
        onDragLeave={handleDragLeave}
        onDrop={handleDrop}
      />
      {!session.stats.isOptimizing && issueSummaries.length > 0 && (
        <div className="canvas-diagnostics" role="status" aria-live="polite">
          <div className="diag-summary-bar">
            <span className="diag-header">{t.diagnosticsSummary(totalIssueCount)}</span>
            {issueSummaries.map((item) => {
              const severe =
                item.kind === 'unrouted' ||
                item.kind === 'conduit' ||
                isSevereNodeIssue(item.kind);
              return (
                <button
                  key={item.kind}
                  type="button"
                  className={`diag-chip${severe ? ' is-severe' : ''}`}
                  disabled={item.nodeIds.length === 0}
                  onClick={() => handleFocusIssueCategory(item.kind, item.nodeIds)}
                >
                  {t.diagnosticLabels[item.kind]} ({item.count})
                </button>
              );
            })}
          </div>
          {inspectedNode && inspectedIssues.length > 0 && (
            <div className="diag-detail">
              <strong className="diag-detail-name">
                {getFacilityNameById(inspectedNode.typeId, lang, facilityMap, catalog.locales)}:
              </strong>{' '}
              {inspectedIssues.map((kind) => t.diagnosticHints[kind]).join(' · ')}
            </div>
          )}
        </div>
      )}
      <div className={`canvas-port-legend${legendExpanded ? '' : ' is-collapsed'}`}>
        <button
          type="button"
          className="port-legend-toggle"
          aria-expanded={legendExpanded}
          title={t.portLegendToggleTooltip}
          onClick={() => setLegendExpanded((prev) => !prev)}
        >
          <span>{t.portLegendTitle}</span>
          <span className="port-legend-chevron" aria-hidden="true">
            {legendExpanded ? '▾' : '▸'}
          </span>
        </button>
        {legendExpanded && (
          <div className="port-legend-body">
            <div className="port-legend-list">
              <div className="port-legend-row">
                <span className="port-swatch is-belt-out" aria-hidden="true" />
                <span className="port-legend-label">{t.portLegendBeltOut}</span>
                <span className="port-legend-desc">{t.portLegendBeltOutDesc}</span>
              </div>
              <div className="port-legend-row">
                <span className="port-swatch is-belt-in" aria-hidden="true" />
                <span className="port-legend-label">{t.portLegendBeltIn}</span>
                <span className="port-legend-desc">{t.portLegendBeltInDesc}</span>
              </div>
              {session.ioLines.region === 'wolong' && (
                <>
                  <div className="port-legend-row">
                    <span className="port-swatch is-pipe-out" aria-hidden="true" />
                    <span className="port-legend-label">{t.portLegendPipeOut}</span>
                    <span className="port-legend-desc">{t.portLegendPipeOutDesc}</span>
                  </div>
                  <div className="port-legend-row">
                    <span className="port-swatch is-pipe-in" aria-hidden="true" />
                    <span className="port-legend-label">{t.portLegendPipeIn}</span>
                    <span className="port-legend-desc">{t.portLegendPipeInDesc}</span>
                  </div>
                  <div className="port-legend-row">
                    <span className="port-swatch is-conduit-in" aria-hidden="true" />
                    <span className="port-legend-label">{t.portLegendConduitIn}</span>
                    <span className="port-legend-desc">{t.portLegendConduitInDesc}</span>
                  </div>
                  <div className="port-legend-row">
                    <span className="port-swatch is-conduit-out" aria-hidden="true" />
                    <span className="port-legend-label">{t.portLegendConduitOut}</span>
                    <span className="port-legend-desc">{t.portLegendConduitOutDesc}</span>
                  </div>
                </>
              )}
            </div>
            <div className="port-legend-hint">{t.portLegendConnectHint}</div>
          </div>
        )}
      </div>
      <div className="canvas-hud">
        <button type="button" className="hud-btn" onClick={fitCamera} title={t.fitViewTooltip}>
          {t.fitView}
        </button>
        {selectedNode && !session.stats.isOptimizing && !isRefining && (
          <button
            type="button"
            className={`hud-btn${selectedNode.pinned ? ' is-pinned' : ''}`}
            aria-pressed={Boolean(selectedNode.pinned)}
            onClick={() => onTogglePinFacility(selectedNode.id, !selectedNode.pinned)}
            title={selectedNode.pinned ? t.unpinFacilityTooltip : t.pinFacilityTooltip}
          >
            {selectedNode.pinned ? t.unpinFacility : t.pinFacility}
          </button>
        )}
        <span className="hud-hint">{t.canvasHudHint}</span>
      </div>
    </div>
  );
}
