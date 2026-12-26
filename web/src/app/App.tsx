import { useCallback, useEffect, useRef, useState } from 'react';
import { createOptimizerBackend, RemoteRefineClient, type OptimizerBackend } from '@/engine';
import { FactoryCanvas } from '@/features/canvas/FactoryCanvas';
import { exportLayoutToPng } from '@/features/canvas/exportPng';
import { isExternalFluidExtractorType } from '@/features/canvas/viewportGeometry';
import { Sidebar } from '@/features/sidebar/Sidebar';
import {
  decodeLayoutFromShareHash,
  detectInitialLanguage,
  encodeLayoutToShareHash,
  findStarterPreset,
  persistLanguage,
  resolveThreadLimits,
  SHARE_HASH_PREFIX,
  UI_MESSAGES,
  type Catalog,
  type Language,
  type LiveFrame,
  type OptimizerOptions,
  type OptimizerStats,
  type RegionMode,
  type SessionState,
  type StarterPresetId,
  type StatusNoteState,
  type WolongConfigUpdate,
} from '@/domain';

const STATS_UI_THROTTLE_MS = 100; // ~10 Hz React stats updates during SA to minimize UI overhead

export default function App() {
  const backendRef = useRef<OptimizerBackend | null>(null);
  const sidebarRef = useRef<HTMLElement | null>(null);
  const liveListenersRef = useRef(new Set<(frame: LiveFrame) => void>());
  const lastStatsPushRef = useRef(0);
  const ioRef = useRef<{ northLen: number; westLen: number }>({ northLen: 0, westLen: 0 });
  const gridRef = useRef<{ width: number; height: number }>({ width: 30, height: 30 });

  const [catalog, setCatalog] = useState<Catalog | null>(null);
  const [session, setSession] = useState<SessionState | null>(null);
  const [liveStats, setLiveStats] = useState<OptimizerStats | null>(null);
  const [liveGrid, setLiveGrid] = useState<{ width: number; height: number } | null>(null);
  const [fitTrigger, setFitTrigger] = useState(0);
  const [isStale, setIsStale] = useState(true);
  const [stepsPerBatch, setStepsPerBatch] = useState(50);
  const [threadCount, setThreadCount] = useState(4);
  const [maxThreads, setMaxThreads] = useState(8);
  const [lang, setLang] = useState<Language>(() => detectInitialLanguage());
  const [selectedNodeId, setSelectedNodeId] = useState<number | null>(null);
  const [draggingFacilityType, setDraggingFacilityType] = useState<string | null>(null);
  const [statusNote, setStatusNote] = useState<StatusNoteState | null>(null);
  const [isRefining, setIsRefining] = useState(false);
  const isRefiningRef = useRef(false);
  const refineAbortRef = useRef<AbortController | null>(null);
  const [remoteRefineError, setRemoteRefineError] = useState<string | null>(null);
  const [error, setError] = useState<string | null>(null);

  useEffect(() => {
    document.documentElement.lang = lang;
    document.title = UI_MESSAGES[lang].appTitle;
  }, [lang]);

  const handleLanguageChange = useCallback((nextLang: Language) => {
    setLang(nextLang);
    persistLanguage(nextLang);
  }, []);

  const applyFullState = useCallback((next: SessionState, markStale?: boolean) => {
    ioRef.current = {
      northLen: next.ioLines.lengths[1] ?? 0,
      westLen: next.ioLines.lengths[3] ?? 0,
    };
    gridRef.current = { width: next.grid.width, height: next.grid.height };
    setSession(next);
    setLiveStats(next.stats);
    setLiveGrid(next.grid);
    if (markStale !== undefined) {
      setIsStale(markStale);
    }
  }, []);

  useEffect(() => {
    let disposed = false;
    const backend = createOptimizerBackend();
    backendRef.current = backend;

    const unsubLive = backend.onLiveFrame((frame) => {
      if (disposed) return;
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
      if (disposed) return;
      applyFullState(next, false);
    });

    backend
      .init()
      .then(async ({ catalog: loadedCatalog, state }) => {
        if (disposed) return;
        const limits = resolveThreadLimits(
          loadedCatalog.defaults,
          typeof navigator !== 'undefined' ? navigator.hardwareConcurrency : undefined,
        );
        setCatalog(loadedCatalog);
        setStepsPerBatch(loadedCatalog.defaults.stepsPerFrame);
        setMaxThreads(limits.maxThreads);
        setThreadCount(limits.defaultThreads);
        applyFullState(state, true);

        const hash = window.location.hash;
        if (hash.startsWith(SHARE_HASH_PREFIX)) {
          const decoded = await decodeLayoutFromShareHash(hash);
          if (disposed) return;
          if (!decoded) {
            setStatusNote({ kind: 'shareLinkInvalid' });
            return;
          }
          const loaded = await backend.loadLayoutJson(decoded);
          if (disposed) return;
          if (loaded.ok) {
            applyFullState(loaded.state, true);
            setFitTrigger((n) => n + 1);
            setStatusNote({
              kind: 'loaded',
              filename: 'URL',
              nodes: loaded.state.nodes.length,
              nets: loaded.state.nets.length,
            });
          } else {
            setStatusNote({ kind: 'shareLinkInvalid' });
          }
        }
      })
      .catch((err) => {
        if (disposed) return;
        setError(err instanceof Error ? err.message : String(err));
      });

    return () => {
      disposed = true;
      refineAbortRef.current?.abort();
      refineAbortRef.current = null;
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
      if (isRefiningRef.current) return;
      backendRef.current?.addFacility(typeId, gx, gy).then(({ id, state }) => {
        applyFullState(state, true);
        setSelectedNodeId(id);
      });
    },
    [applyFullState],
  );

  const handleQuickAddFacility = useCallback(
    (typeId: string) => {
      if (isRefiningRef.current || !session || !catalog) return;
      const ft = catalog.facilities.find((f) => f.id === typeId);
      const w = ft ? ft.gridW : 3;
      const h = ft ? ft.gridH : 3;
      let gx = Math.max(0, Math.floor((session.grid.width - w) / 2));
      let gy = Math.max(0, Math.floor((session.grid.height - h) / 2));

      // In Wolong mode, dock newly added external fluid extractors outside an enabled water edge
      if (
        session.ioLines.region === 'wolong' &&
        isExternalFluidExtractorType(typeId, catalog.constants)
      ) {
        const sides = session.ioLines.waterSides ?? [false, false, false, false];
        if (sides[3]) {
          gx = -w;
        } else if (sides[0]) {
          gy = -h;
        } else if (sides[1]) {
          gx = session.grid.width;
        } else if (sides[2]) {
          gy = session.grid.height;
        }
      }
      handleAddFacility(typeId, gx, gy);
    },
    [catalog, handleAddFacility, session],
  );

  const handleMoveFacility = useCallback(
    (nodeId: number, gx: number, gy: number) => {
      if (isRefiningRef.current) return;
      backendRef.current?.moveFacility(nodeId, gx, gy).then((state) => applyFullState(state, true));
    },
    [applyFullState],
  );

  const handleRotateFacility = useCallback(
    (nodeId: number) => {
      if (isRefiningRef.current) return;
      backendRef.current?.rotateFacility(nodeId).then((state) => applyFullState(state, true));
    },
    [applyFullState],
  );

  const handleRemoveFacility = useCallback(
    (nodeId: number) => {
      if (isRefiningRef.current) return;
      backendRef.current?.removeFacility(nodeId).then((state) => applyFullState(state, true));
    },
    [applyFullState],
  );

  const handleTogglePinFacility = useCallback(
    (nodeId: number, pinned: boolean) => {
      if (isRefiningRef.current) return;
      backendRef.current
        ?.setFacilityPinned(nodeId, pinned)
        .then((state) => applyFullState(state, true));
    },
    [applyFullState],
  );

  const handleAddConnection = useCallback(
    (srcNodeId: number, srcPortIdx: number, dstNodeId: number, dstPortIdx: number) => {
      if (isRefiningRef.current) return;
      backendRef.current
        ?.addConnection(srcNodeId, srcPortIdx, dstNodeId, dstPortIdx)
        .then((state) => applyFullState(state, true));
    },
    [applyFullState],
  );

  const handleRemoveConnectionsOnPort = useCallback(
    (nodeId: number, portIdx: number, isOutput: boolean) => {
      if (isRefiningRef.current) return;
      backendRef.current
        ?.removeConnectionsOnPort(nodeId, portIdx, isOutput)
        .then((state) => applyFullState(state, true));
    },
    [applyFullState],
  );

  const handleAddConduitLink = useCallback(
    (inletNodeId: number, outletNodeId: number) => {
      if (isRefiningRef.current) return;
      backendRef.current
        ?.addConduitLink(inletNodeId, outletNodeId)
        .then((state) => applyFullState(state, true));
    },
    [applyFullState],
  );

  const handleRemoveConduitLinksForNode = useCallback(
    (nodeId: number) => {
      if (isRefiningRef.current) return;
      backendRef.current
        ?.removeConduitLinksForNode(nodeId)
        .then((state) => applyFullState(state, true));
    },
    [applyFullState],
  );

  const handleRegionChange = useCallback(
    (region: RegionMode) => {
      if (isRefiningRef.current) return;
      setSession((prev) =>
        prev ? { ...prev, ioLines: { ...prev.ioLines, region } } : prev,
      );
      setIsStale(true);
      backendRef.current
        ?.setRegionMode(region)
        .then((state) => applyFullState(state, true));
    },
    [applyFullState],
  );

  const handleWolongConfigChange = useCallback(
    (config: WolongConfigUpdate) => {
      if (isRefiningRef.current) return;
      setSession((prev) =>
        prev
          ? {
              ...prev,
              ioLines: {
                ...prev.ioLines,
                waterSides: config.waterSides,
                maxBusPorts: config.maxBusPorts ?? prev.ioLines.maxBusPorts,
                maxBusSections: config.maxBusSections ?? prev.ioLines.maxBusSections,
              },
            }
          : prev,
      );
      setIsStale(true);
      backendRef.current
        ?.setWolongConfig(config)
        .then((state) => applyFullState(state, true));
    },
    [applyFullState],
  );

  const handleIOLinesChange = useCallback(
    (patch: { northLen?: number; westLen?: number }) => {
      if (isRefiningRef.current) return;
      const nextNorth = patch.northLen ?? ioRef.current.northLen;
      const nextWest = patch.westLen ?? ioRef.current.westLen;
      ioRef.current = { northLen: nextNorth, westLen: nextWest };

      // Optimistic local state update prevents async clobbering across rapid N/W edits
      setSession((prev) => {
        if (!prev) return prev;
        const lengths = [...prev.ioLines.lengths];
        lengths[1] = nextNorth;
        lengths[3] = nextWest;
        return { ...prev, ioLines: { ...prev.ioLines, lengths } };
      });
      setIsStale(true);

      backendRef.current
        ?.setIOLineConfig(nextNorth, nextWest)
        .then((state) => applyFullState(state, true));
    },
    [applyFullState],
  );

  const handleGridChange = useCallback(
    (patch: { width?: number; height?: number }) => {
      if (isRefiningRef.current) return;
      const nextW = patch.width ?? gridRef.current.width;
      const nextH = patch.height ?? gridRef.current.height;
      gridRef.current = { width: nextW, height: nextH };
      setLiveGrid({ width: nextW, height: nextH });
      setSession((prev) => (prev ? { ...prev, grid: { width: nextW, height: nextH } } : prev));
      setIsStale(true);

      backendRef.current
        ?.setGridDimensions(nextW, nextH, true)
        .then((state) => applyFullState(state, true));
    },
    [applyFullState],
  );

  const handleOptionsChange = useCallback(
    (patch: Partial<OptimizerOptions>) => {
      if (isRefiningRef.current) return;
      // Optimistic update keeps range sliders and checkboxes instantaneous
      setSession((prev) => (prev ? { ...prev, options: { ...prev.options, ...patch } } : prev));
      const markStale =
        patch.initialTemp !== undefined || patch.coolingRate !== undefined ? true : undefined;
      if (markStale) setIsStale(true);

      backendRef.current?.setOptions(patch).then((state) => {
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
      if (isRefiningRef.current) return;
      backendRef.current?.loadLayoutJson(jsonText).then(({ ok, state }) => {
        if (ok) {
          setSelectedNodeId(null);
          applyFullState(state, true);
          setFitTrigger((n) => n + 1);
          setStatusNote({
            kind: 'loaded',
            filename,
            nodes: state.nodes.length,
            nets: state.nets.length,
          });
        } else {
          setStatusNote({ kind: 'parseFailed', filename });
        }
      });
    },
    [applyFullState],
  );

  const handleExportJson = useCallback(() => {
    backendRef.current?.exportLayoutJson().then((jsonText) => {
      if (!jsonText) {
        setStatusNote({ kind: 'exportFailed' });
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
      setStatusNote({ kind: 'exported' });
    });
  }, []);

  const handleExportPng = useCallback(() => {
    if (!session || !catalog) return;
    exportLayoutToPng(session, catalog, lang)
      .then((filename) => {
        if (filename) {
          setStatusNote({ kind: 'pngExported', filename });
        } else {
          setStatusNote({ kind: 'pngExportFailed' });
        }
      })
      .catch(() => {
        setStatusNote({ kind: 'pngExportFailed' });
      });
  }, [catalog, lang, session]);

  const handleShareLink = useCallback(() => {
    backendRef.current
      ?.exportLayoutJson()
      .then(async (jsonText) => {
        if (!jsonText) {
          setStatusNote({ kind: 'shareFailed' });
          return;
        }
        const hash = await encodeLayoutToShareHash(jsonText);
        window.history.replaceState(null, '', hash);
        const shareUrl = window.location.href;
        if (navigator.clipboard?.writeText) {
          try {
            await navigator.clipboard.writeText(shareUrl);
            setStatusNote({ kind: 'sharedCopied' });
            return;
          } catch {
            // Fall through to URL-bar confirmation if clipboard permission is denied.
          }
        }
        setStatusNote({ kind: 'sharedUrlReady' });
      })
      .catch(() => {
        setStatusNote({ kind: 'shareFailed' });
      });
  }, []);

  const handleLoadPreset = useCallback(
    (presetId: StarterPresetId) => {
      const preset = findStarterPreset(presetId);
      if (!preset) return;
      const presetLabel = UI_MESSAGES[lang].presetLabels[presetId];
      if (window.location.hash.startsWith(SHARE_HASH_PREFIX)) {
        window.history.replaceState(null, '', window.location.pathname + window.location.search);
      }
      handleImportJson(JSON.stringify(preset.layout), presetLabel);
    },
    [handleImportJson, lang],
  );

  const handleClearLayout = useCallback(() => {
    if (isRefiningRef.current || !catalog) return;
    setSelectedNodeId(null);
    if (window.location.hash.startsWith(SHARE_HASH_PREFIX)) {
      window.history.replaceState(null, '', window.location.pathname + window.location.search);
    }
    backendRef.current
      ?.initEmpty(catalog.defaults.gridWidth, catalog.defaults.gridHeight)
      .then((state) => {
        applyFullState(state, true);
        setStatusNote({ kind: 'cleared' });
      });
  }, [applyFullState, catalog]);

  const handleStartSingleThread = useCallback(() => {
    if (isRefiningRef.current) return;
    setIsStale(false);
    setStatusNote(null);
    setLiveStats((prev) =>
      prev ? { ...prev, isSingleThreadRunning: true, isOptimizing: true } : prev,
    );
    backendRef.current?.startSingleThread();
  }, []);

  const handleStartParallel = useCallback(() => {
    if (isRefiningRef.current) return;
    const minThreads = catalog?.defaults.minThreads ?? 1;
    const clampedThreads = Math.max(minThreads, Math.min(maxThreads, threadCount));
    setIsStale(false);
    setStatusNote(null);
    setLiveStats((prev) =>
      prev ? { ...prev, isParallelRunning: true, isOptimizing: true } : prev,
    );
    backendRef.current?.startParallel(clampedThreads, session?.options.maxIterations ?? 0);
  }, [catalog?.defaults.minThreads, maxThreads, session?.options.maxIterations, threadCount]);

  const handleStop = useCallback(() => {
    backendRef.current?.stop().then((state) => applyFullState(state, true));
  }, [applyFullState]);

  const handleUndo = useCallback(() => {
    if (isRefiningRef.current) return;
    backendRef.current?.undo().then((state) => applyFullState(state, true));
  }, [applyFullState]);

  const handleReset = useCallback(() => {
    if (isRefiningRef.current) return;
    backendRef.current?.reset().then((state) => applyFullState(state, true));
  }, [applyFullState]);

  const handleApplyBestValid = useCallback(() => {
    if (isRefiningRef.current) return;
    backendRef.current?.applyBestValid().then((state) => applyFullState(state, false));
  }, [applyFullState]);

  const handleRemoteRefine = useCallback(
    async (url: string) => {
      const backend = backendRef.current;
      if (!backend || !session || liveStats?.isOptimizing || isRefiningRef.current) return;
      const controller = new AbortController();
      refineAbortRef.current = controller;
      isRefiningRef.current = true;
      setIsRefining(true);
      setRemoteRefineError(null);
      try {
        const seed = (session.options.seed ?? -1) >= 0 ? session.options.seed : undefined;
        const budgetMs = (session.options.budgetMs ?? 0) > 0 ? session.options.budgetMs! : 0;
        const timeoutMs = Math.min(330_000, (budgetMs > 0 ? budgetMs : 120_000) + 30_000);
        const client = new RemoteRefineClient(url);
        const next = await client.refine(backend, {
          seed,
          budgetMs,
          options: session.options,
          timeoutMs,
          signal: controller.signal,
        });
        if (controller.signal.aborted) return;
        setSelectedNodeId(null);
        applyFullState(next, false);
        setFitTrigger((n) => n + 1);
      } catch (err) {
        if (controller.signal.aborted) return;
        setRemoteRefineError(err instanceof Error ? err.message : String(err));
      } finally {
        if (refineAbortRef.current === controller) refineAbortRef.current = null;
        isRefiningRef.current = false;
        if (!controller.signal.aborted) setIsRefining(false);
      }
    },
    [applyFullState, liveStats?.isOptimizing, session],
  );

  const t = UI_MESSAGES[lang];

  if (error) {
    return (
      <div className="app-loading">
        <h1>{t.initFailedTitle}</h1>
        <p className="text-error">{error}</p>
      </div>
    );
  }

  if (!catalog || !session || !liveStats || !liveGrid) {
    return (
      <div className="app-loading">
        <p>{t.loadingWasm}</p>
      </div>
    );
  }

  return (
    <div className="app-shell">
      <Sidebar
        ref={sidebarRef}
        lang={lang}
        onLanguageChange={handleLanguageChange}
        catalog={catalog}
        session={session}
        liveStats={liveStats}
        liveGrid={liveGrid}
        isStale={isStale}
        stepsPerBatch={stepsPerBatch}
        threadCount={threadCount}
        maxThreads={maxThreads}
        statusNote={statusNote ? t.formatStatusNote(statusNote) : null}
        isRefining={isRefining}
        remoteRefineError={remoteRefineError}
        onRemoteRefine={handleRemoteRefine}
        onStartFacilityDrag={setDraggingFacilityType}
        onEndFacilityDrag={() => setDraggingFacilityType(null)}
        onQuickAddFacility={handleQuickAddFacility}
        onIOLinesChange={handleIOLinesChange}
        onRegionChange={handleRegionChange}
        onWolongConfigChange={handleWolongConfigChange}
        onImportJson={handleImportJson}
        onExportJson={handleExportJson}
        onExportPng={handleExportPng}
        onShareLink={handleShareLink}
        onLoadPreset={handleLoadPreset}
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
        lang={lang}
        catalog={catalog}
        session={session}
        fitTrigger={fitTrigger}
        subscribeLiveFrame={subscribeLiveFrame}
        draggingFacilityType={draggingFacilityType}
        selectedNodeId={selectedNodeId}
        isRefining={isRefining}
        onSelectNode={setSelectedNodeId}
        onAddFacility={handleAddFacility}
        onMoveFacility={handleMoveFacility}
        onRotateFacility={handleRotateFacility}
        onRemoveFacility={handleRemoveFacility}
        onTogglePinFacility={handleTogglePinFacility}
        onAddConnection={handleAddConnection}
        onRemoveConnectionsOnPort={handleRemoveConnectionsOnPort}
        onAddConduitLink={handleAddConduitLink}
        onRemoveConduitLinksForNode={handleRemoveConduitLinksForNode}
        onClearPaletteDrag={() => setDraggingFacilityType(null)}
        isOverDeleteZone={isOverDeleteZone}
      />
    </div>
  );
}
