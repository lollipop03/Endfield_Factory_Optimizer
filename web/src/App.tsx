import { useCallback, useEffect, useRef, useState } from 'react';
import { createOptimizerBackend } from './api/optimizerClient';
import { FactoryCanvas } from './components/FactoryCanvas';
import { Sidebar } from './components/Sidebar';
import type {
  Catalog,
  LiveFrame,
  OptimizerBackend,
  OptimizerOptions,
  OptimizerStats,
  SessionState,
} from './types/optimizer';

const STATS_UI_THROTTLE_MS = 100; // ~10 Hz React stats updates during SA to minimize UI overhead

export default function App() {
  const backendRef = useRef<OptimizerBackend | null>(null);
  const sidebarRef = useRef<HTMLElement | null>(null);
  const liveListenersRef = useRef(new Set<(frame: LiveFrame) => void>());
  const lastStatsPushRef = useRef(0);

  const [catalog, setCatalog] = useState<Catalog | null>(null);
  const [session, setSession] = useState<SessionState | null>(null);
  const [liveStats, setLiveStats] = useState<OptimizerStats | null>(null);
  const [liveGrid, setLiveGrid] = useState<{ width: number; height: number } | null>(null);
  const [isStale, setIsStale] = useState(true);
  const [stepsPerBatch, setStepsPerBatch] = useState(50);
  const [threadCount, setThreadCount] = useState(4);
  const [selectedNodeId, setSelectedNodeId] = useState<number | null>(null);
  const [draggingFacilityType, setDraggingFacilityType] = useState<string | null>(null);
  const [statusNote, setStatusNote] = useState<string | null>(null);
  const [error, setError] = useState<string | null>(null);

  const applyFullState = useCallback((next: SessionState, markStale?: boolean) => {
    setSession(next);
    setLiveStats(next.stats);
    setLiveGrid(next.grid);
    if (markStale !== undefined) {
      setIsStale(markStale);
    }
  }, []);

  useEffect(() => {
    const backend = createOptimizerBackend();
    backendRef.current = backend;

    const unsubLive = backend.onLiveFrame((frame) => {
      // Forward immediately to canvas ref subscriber (zero React re-render)
      for (const listener of liveListenersRef.current) {
        listener(frame);
      }
      // Throttle sidebar stats DOM updates to ~10 Hz
      const now = performance.now();
      if (now - lastStatsPushRef.current >= STATS_UI_THROTTLE_MS) {
        lastStatsPushRef.current = now;
        setLiveStats(frame.stats);
        setLiveGrid(frame.grid);
      }
    });

    const unsubState = backend.onStateChange((next) => {
      applyFullState(next, false);
    });

    backend
      .init()
      .then(({ catalog: loadedCatalog, state }) => {
        setCatalog(loadedCatalog);
        setStepsPerBatch(loadedCatalog.defaults.stepsPerFrame);
        setThreadCount(loadedCatalog.defaults.defaultThreads);
        applyFullState(state, true);
      })
      .catch((err) => {
        setError(err instanceof Error ? err.message : String(err));
      });

    return () => {
      unsubLive();
      unsubState();
      backend.dispose();
      backendRef.current = null;
    };
  }, [applyFullState]);

  const subscribeLiveFrame = useCallback((listener: (frame: LiveFrame) => void) => {
    liveListenersRef.current.add(listener);
    return () => {
      liveListenersRef.current.delete(listener);
    };
  }, []);

  const isOverDeleteZone = useCallback((clientX: number, clientY: number) => {
    const el = sidebarRef.current;
    if (!el) return false;
    const rect = el.getBoundingClientRect();
    return (
      clientX >= rect.left &&
      clientX <= rect.right &&
      clientY >= rect.top &&
      clientY <= rect.bottom
    );
  }, []);

  const handleAddFacility = useCallback(
    (typeId: string, gx: number, gy: number) => {
      backendRef.current?.addFacility(typeId, gx, gy).then(({ id, state }) => {
        applyFullState(state, true);
        setSelectedNodeId(id);
      });
    },
    [applyFullState],
  );

  const handleQuickAddFacility = useCallback(
    (typeId: string) => {
      if (!session || !catalog) return;
      const ft = catalog.facilities.find((f) => f.id === typeId);
      const w = ft ? ft.gridW : 3;
      const h = ft ? ft.gridH : 3;
      const gx = Math.max(0, Math.floor((session.grid.width - w) / 2));
      const gy = Math.max(0, Math.floor((session.grid.height - h) / 2));
      handleAddFacility(typeId, gx, gy);
    },
    [catalog, handleAddFacility, session],
  );

  const handleMoveFacility = useCallback(
    (nodeId: number, gx: number, gy: number) => {
      backendRef.current?.moveFacility(nodeId, gx, gy).then((state) => applyFullState(state, true));
    },
    [applyFullState],
  );

  const handleRotateFacility = useCallback(
    (nodeId: number) => {
      backendRef.current?.rotateFacility(nodeId).then((state) => applyFullState(state, true));
    },
    [applyFullState],
  );

  const handleRemoveFacility = useCallback(
    (nodeId: number) => {
      backendRef.current?.removeFacility(nodeId).then((state) => applyFullState(state, true));
    },
    [applyFullState],
  );

  const handleAddConnection = useCallback(
    (srcNodeId: number, srcPortIdx: number, dstNodeId: number, dstPortIdx: number) => {
      backendRef.current
        ?.addConnection(srcNodeId, srcPortIdx, dstNodeId, dstPortIdx)
        .then((state) => applyFullState(state, true));
    },
    [applyFullState],
  );

  const handleRemoveConnectionsOnPort = useCallback(
    (nodeId: number, portIdx: number, isOutput: boolean) => {
      backendRef.current
        ?.removeConnectionsOnPort(nodeId, portIdx, isOutput)
        .then((state) => applyFullState(state, true));
    },
    [applyFullState],
  );

  const handleIOLinesChange = useCallback(
    (northLen: number, westLen: number) => {
      backendRef.current
        ?.setIOLineConfig(northLen, westLen)
        .then((state) => applyFullState(state, true));
    },
    [applyFullState],
  );

  const handleGridChange = useCallback(
    (width: number, height: number) => {
      setLiveGrid({ width, height });
      backendRef.current
        ?.setGridDimensions(width, height, true)
        .then((state) => applyFullState(state, true));
    },
    [applyFullState],
  );

  const handleOptionsChange = useCallback(
    (patch: Partial<OptimizerOptions>) => {
      backendRef.current?.setOptions(patch).then((state) => {
        const markStale =
          patch.initialTemp !== undefined || patch.coolingRate !== undefined ? true : undefined;
        applyFullState(state, markStale);
      });
    },
    [applyFullState],
  );

  const handleStepsPerBatchChange = useCallback((steps: number) => {
    setStepsPerBatch(steps);
    backendRef.current?.setStepsPerBatch(steps);
  }, []);

  const handleImportJson = useCallback(
    (jsonText: string, filename: string) => {
      backendRef.current?.loadLayoutJson(jsonText).then(({ ok, state }) => {
        if (ok) {
          setSelectedNodeId(null);
          applyFullState(state, true);
          setStatusNote(`Loaded ${filename} (${state.nodes.length} nodes, ${state.nets.length} nets)`);
        } else {
          setStatusNote(`Failed to parse ${filename}`);
        }
      });
    },
    [applyFullState],
  );

  const handleExportJson = useCallback(() => {
    backendRef.current?.exportLayoutJson().then((jsonText) => {
      if (!jsonText) {
        setStatusNote('Failed to export layout JSON');
        return;
      }
      const blob = new Blob([jsonText], { type: 'application/json' });
      const url = URL.createObjectURL(blob);
      const link = document.createElement('a');
      link.href = url;
      link.download = 'layout.json';
      document.body.appendChild(link);
      link.click();
      link.remove();
      URL.revokeObjectURL(url);
      setStatusNote('Exported layout.json');
    });
  }, []);

  const handleClearLayout = useCallback(() => {
    if (!catalog) return;
    setSelectedNodeId(null);
    backendRef.current
      ?.initEmpty(catalog.defaults.gridWidth, catalog.defaults.gridHeight)
      .then((state) => {
        applyFullState(state, true);
        setStatusNote('Cleared layout');
      });
  }, [applyFullState, catalog]);

  const handleStartSingleThread = useCallback(() => {
    setIsStale(false);
    setStatusNote(null);
    setLiveStats((prev) =>
      prev ? { ...prev, isSingleThreadRunning: true, isOptimizing: true } : prev,
    );
    backendRef.current?.startSingleThread();
  }, []);

  const handleStartParallel = useCallback(() => {
    setIsStale(false);
    setStatusNote(null);
    setLiveStats((prev) =>
      prev ? { ...prev, isParallelRunning: true, isOptimizing: true } : prev,
    );
    backendRef.current?.startParallel(threadCount, session?.options.maxIterations ?? 0);
  }, [session?.options.maxIterations, threadCount]);

  const handleStop = useCallback(() => {
    backendRef.current?.stop().then((state) => applyFullState(state, true));
  }, [applyFullState]);

  const handleUndo = useCallback(() => {
    backendRef.current?.undo().then((state) => applyFullState(state, true));
  }, [applyFullState]);

  const handleReset = useCallback(() => {
    backendRef.current?.reset().then((state) => applyFullState(state, true));
  }, [applyFullState]);

  const handleApplyBestValid = useCallback(() => {
    backendRef.current?.applyBestValid().then((state) => applyFullState(state, false));
  }, [applyFullState]);

  if (error) {
    return (
      <div className="app-loading">
        <h1>Failed to initialize WebAssembly optimizer</h1>
        <p className="text-error">{error}</p>
      </div>
    );
  }

  if (!catalog || !session || !liveStats || !liveGrid) {
    return (
      <div className="app-loading">
        <p>Loading Endfield Factory Optimizer (WASM)...</p>
      </div>
    );
  }

  return (
    <div className="app-shell">
      <Sidebar
        ref={sidebarRef}
        catalog={catalog}
        session={session}
        liveStats={liveStats}
        liveGrid={liveGrid}
        isStale={isStale}
        stepsPerBatch={stepsPerBatch}
        threadCount={threadCount}
        statusNote={statusNote}
        onStartFacilityDrag={setDraggingFacilityType}
        onEndFacilityDrag={() => setDraggingFacilityType(null)}
        onQuickAddFacility={handleQuickAddFacility}
        onIOLinesChange={handleIOLinesChange}
        onImportJson={handleImportJson}
        onExportJson={handleExportJson}
        onClearLayout={handleClearLayout}
        onGridChange={handleGridChange}
        onOptionsChange={handleOptionsChange}
        onStepsPerBatchChange={handleStepsPerBatchChange}
        onThreadCountChange={setThreadCount}
        onStartSingleThread={handleStartSingleThread}
        onStartParallel={handleStartParallel}
        onStop={handleStop}
        onUndo={handleUndo}
        onReset={handleReset}
        onApplyBestValid={handleApplyBestValid}
      />
      <FactoryCanvas
        catalog={catalog}
        session={session}
        subscribeLiveFrame={subscribeLiveFrame}
        draggingFacilityType={draggingFacilityType}
        selectedNodeId={selectedNodeId}
        onSelectNode={setSelectedNodeId}
        onAddFacility={handleAddFacility}
        onMoveFacility={handleMoveFacility}
        onRotateFacility={handleRotateFacility}
        onRemoveFacility={handleRemoveFacility}
        onAddConnection={handleAddConnection}
        onRemoveConnectionsOnPort={handleRemoveConnectionsOnPort}
        onClearPaletteDrag={() => setDraggingFacilityType(null)}
        isOverDeleteZone={isOverDeleteZone}
      />
    </div>
  );
}
