import { useRef, useState, type ChangeEvent } from 'react';
import {
  STARTER_PRESETS,
  UI_MESSAGES,
  type Catalog,
  type Language,
  type OptimizerOptions,
  type OptimizerStats,
  type SessionState,
  type StarterPresetId,
} from '@/domain';

export interface ControlsTabProps {
  lang: Language;
  catalog: Catalog;
  session: SessionState;
  liveStats: OptimizerStats;
  liveGrid: { width: number; height: number };
  isStale: boolean;
  stepsPerBatch: number;
  threadCount: number;
  maxThreads: number;
  statusNote: string | null;
  isRefining: boolean;
  remoteRefineError: string | null;
  onRemoteRefine: (url: string) => void;
  onImportJson: (jsonText: string, filename: string) => void;
  onExportJson: () => void;
  onExportPng: () => void;
  onShareLink: () => void;
  onLoadPreset: (presetId: StarterPresetId) => void;
  onClearLayout: () => void;
  onGridChange: (patch: { width?: number; height?: number }) => void;
  onOptionsChange: (patch: Partial<OptimizerOptions>) => void;
  onStepsPerBatchChange: (steps: number) => void;
  onThreadCountChange: (threads: number) => void;
  onStartSingleThread: () => void;
  onStartParallel: () => void;
  onStop: () => void;
  onUndo: () => void;
  onReset: () => void;
  onApplyBestValid: () => void;
}

export function ControlsTab({
  lang,
  catalog,
  session,
  liveStats,
  liveGrid,
  isStale,
  stepsPerBatch,
  threadCount,
  maxThreads,
  statusNote,
  isRefining,
  remoteRefineError,
  onRemoteRefine,
  onImportJson,
  onExportJson,
  onExportPng,
  onShareLink,
  onLoadPreset,
  onClearLayout,
  onGridChange,
  onOptionsChange,
  onStepsPerBatchChange,
  onThreadCountChange,
  onStartSingleThread,
  onStartParallel,
  onStop,
  onUndo,
  onReset,
  onApplyBestValid,
}: ControlsTabProps) {
  const fileInputRef = useRef<HTMLInputElement | null>(null);
  const [refineUrl, setRefineUrl] = useState('http://127.0.0.1:8787/refine');
  const [seedDraft, setSeedDraft] = useState<string | null>(null);
  const [budgetDraft, setBudgetDraft] = useState<string | null>(null);
  const { defaults } = catalog;
  const { options } = session;
  const optimizing = liveStats.isOptimizing;

  const commitSeed = () => {
    if (seedDraft === null) return;
    const raw = seedDraft.trim();
    setSeedDraft(null);
    const current = options.seed ?? -1;
    let next = -1;
    if (raw) {
      const parsed = Number(raw);
      if (Number.isFinite(parsed) && parsed >= 0) {
        next = Math.min(2147483647, Math.floor(parsed));
      }
    }
    if (next !== current) onOptionsChange({ seed: next });
  };

  const commitBudget = () => {
    if (budgetDraft === null) return;
    const raw = budgetDraft.trim();
    setBudgetDraft(null);
    const current = options.budgetMs ?? 0;
    let next = 0;
    if (raw) {
      const parsed = Number(raw);
      if (Number.isFinite(parsed) && parsed > 0) {
        next = Math.min(300000, Math.floor(parsed));
      }
    }
    if (next !== current) onOptionsChange({ budgetMs: next });
  };
  const maxGridW = Math.max(defaults.guiMaxGridSize, liveGrid.width);
  const maxGridH = Math.max(defaults.guiMaxGridSize, liveGrid.height);
  const t = UI_MESSAGES[lang];

  const handleFileChange = (event: ChangeEvent<HTMLInputElement>) => {
    const file = event.target.files?.[0];
    if (!file) return;
    file.text().then((text) => {
      onImportJson(text, file.name);
    });
    event.target.value = '';
  };

  const effectiveThreadCount = Math.max(defaults.minThreads, Math.min(maxThreads, threadCount));

  let statusLabel: string;
  let statusClass: string;
  if (liveStats.isSingleThreadRunning) {
    statusLabel = t.statusOptimizingST;
    statusClass = 'status-warn';
  } else if (liveStats.isParallelRunning) {
    statusLabel = t.statusOptimizingMT(effectiveThreadCount);
    statusClass = 'status-cyan';
  } else if (isStale) {
    statusLabel = t.statusIdle;
    statusClass = 'status-muted';
  } else if (!liveStats.isValid) {
    statusLabel = t.statusFail;
    statusClass = 'status-err';
  } else {
    statusLabel = t.statusSuccess;
    statusClass = 'status-ok';
  }

  const bestGridDiffers =
    liveStats.hasBestValid &&
    (liveStats.bestValidGridW !== liveGrid.width || liveStats.bestValidGridH !== liveGrid.height);

  return (
    <div className="tab-body">
      {/* File & Project */}
      <div className="section-label">{t.sectionFileProject}</div>
      <div className="btn-row">
        <input
          ref={fileInputRef}
          type="file"
          accept=".json,application/json"
          hidden
          onChange={handleFileChange}
        />
        <button
          type="button"
          className="btn"
          disabled={optimizing || isRefining}
          onClick={() => fileInputRef.current?.click()}
        >
          {t.importJson}
        </button>
        <button type="button" className="btn" disabled={optimizing || isRefining} onClick={onExportJson}>
          {t.exportJson}
        </button>
        <button
          type="button"
          className="btn btn-subtle"
          disabled={optimizing || isRefining}
          onClick={onClearLayout}
          title={t.clearLayoutTooltip}
        >
          {t.clearLayout}
        </button>
      </div>
      <div className="btn-row">
        <button type="button" className="btn" disabled={optimizing || isRefining} onClick={onExportPng}>
          {t.exportPng}
        </button>
        <button type="button" className="btn" disabled={optimizing || isRefining} onClick={onShareLink}>
          {t.shareLink}
        </button>
      </div>
      <select
        className="preset-select"
        aria-label={t.loadPresetPlaceholder}
        disabled={optimizing || isRefining}
        value=""
        onChange={(e) => {
          const presetId = e.target.value as StarterPresetId | '';
          if (presetId) onLoadPreset(presetId);
        }}
      >
        <option value="" disabled>
          {t.loadPresetPlaceholder}
        </option>
        {STARTER_PRESETS.map((preset) => (
          <option key={preset.id} value={preset.id}>
            {t.presetLabels[preset.id]}
          </option>
        ))}
      </select>
      {statusNote && <div className="status-note">{statusNote}</div>}

      {/* Target Box */}
      <div className="section-label">{t.sectionTargetBox}</div>
      <label className="slider-row">
        <span className="slider-header">
          <span>{t.width}</span>
          <span className="mono">{liveGrid.width}</span>
        </span>
        <input
          type="range"
          min={defaults.guiMinGridSize}
          max={maxGridW}
          step={1}
          disabled={isRefining}
          value={Math.min(maxGridW, Math.max(defaults.guiMinGridSize, liveGrid.width))}
          onChange={(e) => onGridChange({ width: Number(e.target.value) })}
        />
      </label>
      <label className="slider-row">
        <span className="slider-header">
          <span>{t.height}</span>
          <span className="mono">{liveGrid.height}</span>
        </span>
        <input
          type="range"
          min={defaults.guiMinGridSize}
          max={maxGridH}
          step={1}
          disabled={isRefining}
          value={Math.min(maxGridH, Math.max(defaults.guiMinGridSize, liveGrid.height))}
          onChange={(e) => onGridChange({ height: Number(e.target.value) })}
        />
      </label>

      {/* SA Parameters */}
      <div className="section-label">{t.sectionSaParameters}</div>
      <label className="slider-row">
        <span className="slider-header">
          <span>{t.initTemp}</span>
          <span className="mono">{options.initialTemp.toFixed(0)}</span>
        </span>
        <input
          type="range"
          min={Math.round(defaults.minInitialTemp)}
          max={Math.round(defaults.maxInitialTemp)}
          step={1}
          disabled={optimizing || isRefining}
          value={Math.round(options.initialTemp)}
          onChange={(e) => onOptionsChange({ initialTemp: Number(e.target.value) })}
        />
      </label>

      <label className="slider-row">
        <span className="slider-header">
          <span>{t.coolingRate}</span>
          <span className="mono">{options.coolingRate.toFixed(5)}</span>
        </span>
        <input
          type="range"
          min={Number(defaults.minCoolingRate.toFixed(5))}
          max={Number(defaults.maxCoolingRate.toFixed(5))}
          step={0.00001}
          disabled={optimizing || isRefining}
          value={Number(options.coolingRate.toFixed(5))}
          onChange={(e) => onOptionsChange({ coolingRate: Number(e.target.value) })}
        />
      </label>

      <label className="slider-row">
        <span className="slider-header">
          <span>{t.stepsPerBatch}</span>
          <span className="mono">{stepsPerBatch}</span>
        </span>
        <input
          type="range"
          min={defaults.minStepsPerFrame}
          max={defaults.maxStepsPerFrame}
          step={1}
          value={stepsPerBatch}
          onChange={(e) => onStepsPerBatchChange(Number(e.target.value))}
        />
      </label>

      {catalog.supportsParallel && (
        <label className="slider-row">
          <span className="slider-header">
            <span>{t.threads}</span>
            <span className="mono">{effectiveThreadCount}</span>
          </span>
          <input
            type="range"
            min={defaults.minThreads}
            max={maxThreads}
            step={1}
            disabled={optimizing || isRefining || maxThreads <= defaults.minThreads}
            value={effectiveThreadCount}
            onChange={(e) => onThreadCountChange(Number(e.target.value))}
          />
        </label>
      )}

      <label className="field-row">
        <span>{t.seed}</span>
        <input
          type="number"
          className="text-input mono"
          min={0}
          max={2147483647}
          step={1}
          disabled={optimizing || isRefining}
          placeholder={t.seedRandomPlaceholder}
          value={seedDraft !== null ? seedDraft : (options.seed ?? -1) >= 0 ? String(options.seed) : ''}
          onChange={(e) => setSeedDraft(e.target.value)}
          onBlur={commitSeed}
          onKeyDown={(e) => {
            if (e.key === 'Enter') e.currentTarget.blur();
          }}
        />
      </label>

      <label className="field-row">
        <span>{t.budgetMs}</span>
        <input
          type="number"
          className="text-input mono"
          min={0}
          max={300000}
          step={500}
          disabled={optimizing || isRefining}
          placeholder={t.budgetUnlimitedPlaceholder}
          value={budgetDraft !== null ? budgetDraft : (options.budgetMs ?? 0) > 0 ? String(options.budgetMs) : ''}
          onChange={(e) => setBudgetDraft(e.target.value)}
          onBlur={commitBudget}
          onKeyDown={(e) => {
            if (e.key === 'Enter') e.currentTarget.blur();
          }}
        />
      </label>

      {/* Controls */}
      <div className="section-label">{t.sectionControls}</div>
      <div className="checkbox-group">
        <label className="checkbox-row">
          <input
            type="checkbox"
            disabled={isRefining}
            checked={options.autoShrink}
            onChange={(e) => onOptionsChange({ autoShrink: e.target.checked })}
          />
          <span>{t.autoShrinkBox}</span>
        </label>
        <label className="checkbox-row">
          <input
            type="checkbox"
            disabled={isRefining}
            checked={options.enableLP}
            onChange={(e) => onOptionsChange({ enableLP: e.target.checked })}
          />
          <span>{t.enableLPCompaction}</span>
        </label>
        <label className="checkbox-row">
          <input
            type="checkbox"
            disabled={optimizing || isRefining}
            checked={options.enableDynamicPorts}
            onChange={(e) => onOptionsChange({ enableDynamicPorts: e.target.checked })}
          />
          <span>{t.dynamicPortRouting}</span>
        </label>
        <label className="checkbox-row" title={t.autoManagePylonsTooltip}>
          <input
            type="checkbox"
            disabled={isRefining}
            checked={options.autoManagePylons}
            onChange={(e) => onOptionsChange({ autoManagePylons: e.target.checked })}
          />
          <span>{t.autoManagePylons}</span>
        </label>
      </div>

      {!optimizing ? (
        <div className="btn-stack">
          <div className="btn-row">
            <button
              type="button"
              className="btn btn-primary"
              disabled={isRefining || session.nodes.length === 0}
              onClick={onStartSingleThread}
            >
              {t.startSTSA}
            </button>
            <button
              type="button"
              className="btn"
              disabled={isRefining || !catalog.supportsParallel || session.nodes.length === 0}
              onClick={onStartParallel}
              title={
                catalog.supportsParallel
                  ? t.startMTSATooltipSupported
                  : t.startMTSATooltipUnsupported
              }
            >
              {t.startMTSA}
            </button>
          </div>
          {liveStats.canUndo && (
            <button type="button" className="btn" disabled={isRefining} onClick={onUndo}>
              {t.undoOptimization}
            </button>
          )}
          {session.nodes.length > 0 && (
            <button type="button" className="btn btn-subtle" disabled={isRefining} onClick={onReset}>
              {t.resetPositions}
            </button>
          )}
        </div>
      ) : (
        <button type="button" className="btn btn-danger" onClick={onStop}>
          {liveStats.isParallelRunning ? t.abortParallelSA : t.stopSingleThread}
        </button>
      )}

      {liveStats.hasBestValid && !optimizing && (
        <button type="button" className="btn btn-ok" disabled={isRefining} onClick={onApplyBestValid}>
          {t.applyBestValid}
          {bestGridDiffers ? ` (${liveStats.bestValidGridW}x${liveStats.bestValidGridH})` : ''}
        </button>
      )}

      {/* Remote Refine */}
      <div className="section-label">{t.sectionRemoteRefine}</div>
      <div className="btn-row refine-row">
        <input
          type="url"
          className="text-input mono"
          aria-label={t.sectionRemoteRefine}
          placeholder={t.remoteRefineUrlPlaceholder}
          disabled={optimizing || isRefining}
          value={refineUrl}
          onChange={(e) => setRefineUrl(e.target.value)}
        />
        <button
          type="button"
          className="btn"
          disabled={optimizing || isRefining || session.nodes.length === 0 || !refineUrl.trim()}
          onClick={() => onRemoteRefine(refineUrl.trim())}
        >
          {isRefining ? t.remoteRefiningButton : t.remoteRefineButton}
        </button>
      </div>
      {remoteRefineError && <div className="status-note status-err">{remoteRefineError}</div>}

      {/* Stats */}
      <div className="section-label">{t.sectionStats}</div>
      <div className="stats-table mono">
        <div className="stat-row">
          <span>{t.statStatus}</span>
          <span className={statusClass}>{statusLabel}</span>
        </div>
        <div className="stat-row">
          <span>{t.statTemperature}</span>
          <span>{liveStats.temperature.toFixed(4)}</span>
        </div>
        <div className="stat-row">
          <span>{t.statIteration}</span>
          <span>{liveStats.iteration}</span>
        </div>
        <div className="stat-row">
          <span>{t.statEnergy}</span>
          <span>{liveStats.energy}</span>
        </div>
        <div className="stat-row">
          <span>{t.statBestEnergy}</span>
          <span>{liveStats.hasBest && liveStats.bestEnergy !== null ? liveStats.bestEnergy : 'N/A'}</span>
        </div>
        <div className="stat-row">
          <span>{t.statRegion}</span>
          <span>{session.ioLines.region === 'wolong' ? t.regionWolongShort : t.regionValleyLabel}</span>
        </div>
        <div className="stat-row">
          <span>{t.statGrid}</span>
          <span>
            {liveGrid.width}&times;{liveGrid.height}
          </span>
        </div>
        {session.nodes.length > 0 && (
          <>
            <div className="stat-divider" />
            <div className="stat-row stat-sub">
              <span>{t.statWireLength}</span>
              <span>{liveStats.wireLen}</span>
            </div>
            <div className="stat-row stat-sub">
              <span>{t.statOverlapArea}</span>
              <span>{liveStats.overlap}</span>
            </div>
            <div className="stat-row stat-sub">
              <span>{t.statOobPenalty}</span>
              <span>{liveStats.oob}</span>
            </div>
            <div className="stat-row stat-sub">
              <span>{t.statRoutingFailures}</span>
              <span>{liveStats.unrouted}</span>
            </div>
            <div className="stat-row stat-sub">
              <span>{t.statBendsCount}</span>
              <span>{liveStats.bends}</span>
            </div>
            <div className="stat-row stat-sub">
              <span>{t.statUnpoweredPenalty}</span>
              <span>{liveStats.powerPenalty}</span>
            </div>
            <div className="stat-row stat-sub">
              <span>{t.statIORegionPenalty}</span>
              <span>{liveStats.ioLinePenalty}</span>
            </div>
            {(liveStats.regionPenalty ?? 0) > 0 && (
              <div className="stat-row stat-sub status-err">
                <span>&nbsp;&nbsp;{t.statIllegalRegionFac}</span>
                <span>{liveStats.regionPenalty}</span>
              </div>
            )}
            {(liveStats.busPenalty ?? 0) > 0 && (
              <div className="stat-row stat-sub status-err">
                <span>&nbsp;&nbsp;{t.statDepotBusPenalty}</span>
                <span>{liveStats.busPenalty}</span>
              </div>
            )}
            {(liveStats.waterPenalty ?? 0) > 0 && (
              <div className="stat-row stat-sub status-err">
                <span>&nbsp;&nbsp;{t.statWaterEntryPenalty}</span>
                <span>{liveStats.waterPenalty}</span>
              </div>
            )}
            {(liveStats.conduitPenalty ?? 0) > 0 && (
              <div className="stat-row stat-sub status-err">
                <span>&nbsp;&nbsp;{t.statConduitPenalty}</span>
                <span>{liveStats.conduitPenalty}</span>
              </div>
            )}
          </>
        )}
        <div className="stat-divider" />
        <div className="stat-row stat-sub">
          <span>{t.statNodesNets}</span>
          <span>
            {session.nodes.length} | {session.nets.length}
          </span>
        </div>
        <div className="stat-row stat-sub">
          <span>{t.statPhase}</span>
          <span>{liveStats.phase ?? 'idle'}</span>
        </div>
        <div className="stat-row stat-sub">
          <span>{t.statProgress}</span>
          <span>{Math.round(liveStats.progressPercent ?? 0)}%</span>
        </div>
        {(session.paretoFrontier?.length ?? 0) > 0 && (
          <>
            <div className="stat-divider" />
            <div className="stat-row stat-sub">
              <span>{t.statPareto}</span>
              <span>{session.paretoFrontier!.length}</span>
            </div>
            {session.paretoFrontier!.slice(0, 3).map((pt, idx) => (
              <div
                key={`${pt.gridW}x${pt.gridH}-${idx}`}
                className="stat-row stat-sub"
              >
                <span>
                  &nbsp;&nbsp;{pt.gridW}&times;{pt.gridH} ({pt.area})
                </span>
                <span>
                  L={pt.routedLength} B={pt.bends}
                </span>
              </div>
            ))}
          </>
        )}
      </div>
    </div>
  );
}
