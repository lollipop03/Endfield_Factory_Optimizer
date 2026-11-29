import { useRef, type ChangeEvent } from 'react';
import type {
  Catalog,
  OptimizerOptions,
  OptimizerStats,
  SessionState,
} from '@/domain';

export interface ControlsTabProps {
  catalog: Catalog;
  session: SessionState;
  liveStats: OptimizerStats;
  liveGrid: { width: number; height: number };
  isStale: boolean;
  stepsPerBatch: number;
  threadCount: number;
  statusNote: string | null;
  onImportJson: (jsonText: string, filename: string) => void;
  onExportJson: () => void;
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
  catalog,
  session,
  liveStats,
  liveGrid,
  isStale,
  stepsPerBatch,
  threadCount,
  statusNote,
  onImportJson,
  onExportJson,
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
  const { defaults } = catalog;
  const { options } = session;
  const optimizing = liveStats.isOptimizing;

  const handleFileChange = (event: ChangeEvent<HTMLInputElement>) => {
    const file = event.target.files?.[0];
    if (!file) return;
    file.text().then((text) => {
      onImportJson(text, file.name);
    });
    event.target.value = '';
  };

  let statusLabel = 'NO';
  let statusClass = 'status-muted';
  if (liveStats.isSingleThreadRunning) {
    statusLabel = 'OPTIMIZING (ST)';
    statusClass = 'status-warn';
  } else if (liveStats.isParallelRunning) {
    statusLabel = `OPTIMIZING (MT: ${threadCount})`;
    statusClass = 'status-cyan';
  } else if (isStale) {
    statusLabel = 'NO';
    statusClass = 'status-muted';
  } else if (!liveStats.isValid) {
    statusLabel = 'FAIL';
    statusClass = 'status-err';
  } else {
    statusLabel = 'SUCCESS';
    statusClass = 'status-ok';
  }

  const bestGridDiffers =
    liveStats.hasBestValid &&
    (liveStats.bestValidGridW !== liveGrid.width || liveStats.bestValidGridH !== liveGrid.height);

  return (
    <div className="tab-body">
      {/* File & Project */}
      <div className="section-label">File &amp; Project</div>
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
          disabled={optimizing}
          onClick={() => fileInputRef.current?.click()}
        >
          Import JSON
        </button>
        <button type="button" className="btn" disabled={optimizing} onClick={onExportJson}>
          Export JSON
        </button>
        <button
          type="button"
          className="btn btn-subtle"
          disabled={optimizing}
          onClick={onClearLayout}
          title="Start a blank layout"
        >
          Clear
        </button>
      </div>
      {statusNote && <div className="status-note">{statusNote}</div>}

      {/* Target Box */}
      <div className="section-label">Target Box</div>
      <label className="slider-row">
        <span className="slider-header">
          <span>Width</span>
          <span className="mono">{liveGrid.width}</span>
        </span>
        <input
          type="range"
          min={defaults.guiMinGridSize}
          max={defaults.guiMaxGridSize}
          step={1}
          value={Math.min(defaults.guiMaxGridSize, Math.max(defaults.guiMinGridSize, liveGrid.width))}
          onChange={(e) => onGridChange({ width: Number(e.target.value) })}
        />
      </label>
      <label className="slider-row">
        <span className="slider-header">
          <span>Height</span>
          <span className="mono">{liveGrid.height}</span>
        </span>
        <input
          type="range"
          min={defaults.guiMinGridSize}
          max={defaults.guiMaxGridSize}
          step={1}
          value={Math.min(defaults.guiMaxGridSize, Math.max(defaults.guiMinGridSize, liveGrid.height))}
          onChange={(e) => onGridChange({ height: Number(e.target.value) })}
        />
      </label>

      {/* SA Parameters */}
      <div className="section-label">SA Parameters</div>
      <label className="slider-row">
        <span className="slider-header">
          <span>Init Temp</span>
          <span className="mono">{options.initialTemp.toFixed(0)}</span>
        </span>
        <input
          type="range"
          min={Math.round(defaults.minInitialTemp)}
          max={Math.round(defaults.maxInitialTemp)}
          step={1}
          disabled={optimizing}
          value={Math.round(options.initialTemp)}
          onChange={(e) => onOptionsChange({ initialTemp: Number(e.target.value) })}
        />
      </label>

      <label className="slider-row">
        <span className="slider-header">
          <span>Cooling Rate</span>
          <span className="mono">{options.coolingRate.toFixed(5)}</span>
        </span>
        <input
          type="range"
          min={Number(defaults.minCoolingRate.toFixed(5))}
          max={Number(defaults.maxCoolingRate.toFixed(5))}
          step={0.00001}
          disabled={optimizing}
          value={Number(options.coolingRate.toFixed(5))}
          onChange={(e) => onOptionsChange({ coolingRate: Number(e.target.value) })}
        />
      </label>

      <label className="slider-row">
        <span className="slider-header">
          <span>Steps/Batch (ST-SA)</span>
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
            <span>Threads (MT-SA)</span>
            <span className="mono">{threadCount}</span>
          </span>
          <input
            type="range"
            min={defaults.minThreads}
            max={defaults.maxThreads}
            step={1}
            disabled={optimizing}
            value={threadCount}
            onChange={(e) => onThreadCountChange(Number(e.target.value))}
          />
        </label>
      )}

      {/* Controls */}
      <div className="section-label">Controls</div>
      <div className="checkbox-group">
        <label className="checkbox-row">
          <input
            type="checkbox"
            checked={options.autoShrink}
            onChange={(e) => onOptionsChange({ autoShrink: e.target.checked })}
          />
          <span>Auto-Shrink Box</span>
        </label>
        <label className="checkbox-row">
          <input
            type="checkbox"
            checked={options.enableLP}
            onChange={(e) => onOptionsChange({ enableLP: e.target.checked })}
          />
          <span>Enable LP Compaction</span>
        </label>
        <label className="checkbox-row">
          <input
            type="checkbox"
            disabled={optimizing}
            checked={options.enableDynamicPorts}
            onChange={(e) => onOptionsChange({ enableDynamicPorts: e.target.checked })}
          />
          <span>Dynamic Port Routing</span>
        </label>
      </div>

      {!optimizing ? (
        <div className="btn-stack">
          <div className="btn-row">
            <button
              type="button"
              className="btn btn-primary"
              disabled={session.nodes.length === 0}
              onClick={onStartSingleThread}
            >
              Start ST-SA
            </button>
            <button
              type="button"
              className="btn"
              disabled={!catalog.supportsParallel || session.nodes.length === 0}
              onClick={onStartParallel}
              title={
                catalog.supportsParallel
                  ? 'Run parallel Multi-Threaded SA'
                  : 'Built without WASM pthreads (rebuild with -DENABLE_WASM_THREADS=ON for MT-SA)'
              }
            >
              Start MT-SA
            </button>
          </div>
          {liveStats.canUndo && (
            <button type="button" className="btn" onClick={onUndo}>
              Undo Optimization
            </button>
          )}
          {session.nodes.length > 0 && (
            <button type="button" className="btn btn-subtle" onClick={onReset}>
              Reset Positions
            </button>
          )}
        </div>
      ) : (
        <button type="button" className="btn btn-danger" onClick={onStop}>
          {liveStats.isParallelRunning ? 'Abort Parallel SA' : 'Stop Single-Thread'}
        </button>
      )}

      {liveStats.hasBestValid && !optimizing && (
        <button type="button" className="btn btn-ok" onClick={onApplyBestValid}>
          Apply Best Valid Result
          {bestGridDiffers ? ` (${liveStats.bestValidGridW}x${liveStats.bestValidGridH})` : ''}
        </button>
      )}

      {/* Stats */}
      <div className="section-label">Stats</div>
      <div className="stats-table mono">
        <div className="stat-row">
          <span>Status</span>
          <span className={statusClass}>{statusLabel}</span>
        </div>
        <div className="stat-row">
          <span>Temperature</span>
          <span>{liveStats.temperature.toFixed(4)}</span>
        </div>
        <div className="stat-row">
          <span>Iteration</span>
          <span>{liveStats.iteration}</span>
        </div>
        <div className="stat-row">
          <span>Energy</span>
          <span>{liveStats.energy}</span>
        </div>
        <div className="stat-row">
          <span>Best Energy</span>
          <span>{liveStats.hasBest && liveStats.bestEnergy !== null ? liveStats.bestEnergy : 'N/A'}</span>
        </div>
        <div className="stat-row">
          <span>Region</span>
          <span>{session.ioLines.region === 'wolong' ? 'Wolong' : 'Valley IV'}</span>
        </div>
        <div className="stat-row">
          <span>Grid</span>
          <span>
            {liveGrid.width}&times;{liveGrid.height}
          </span>
        </div>
        {session.nodes.length > 0 && (
          <>
            <div className="stat-divider" />
            <div className="stat-row stat-sub">
              <span>Wire Length</span>
              <span>{liveStats.wireLen}</span>
            </div>
            <div className="stat-row stat-sub">
              <span>Overlap Area</span>
              <span>{liveStats.overlap}</span>
            </div>
            <div className="stat-row stat-sub">
              <span>OOB Penalty</span>
              <span>{liveStats.oob}</span>
            </div>
            <div className="stat-row stat-sub">
              <span>Routing Failures</span>
              <span>{liveStats.unrouted}</span>
            </div>
            <div className="stat-row stat-sub">
              <span>Bends Count</span>
              <span>{liveStats.bends}</span>
            </div>
            <div className="stat-row stat-sub">
              <span>Unpowered Penalty</span>
              <span>{liveStats.powerPenalty}</span>
            </div>
            <div className="stat-row stat-sub">
              <span>IO / Region Penalty</span>
              <span>{liveStats.ioLinePenalty}</span>
            </div>
            {(liveStats.regionPenalty ?? 0) > 0 && (
              <div className="stat-row stat-sub status-err">
                <span>&nbsp;&nbsp;Illegal Region Fac.</span>
                <span>{liveStats.regionPenalty}</span>
              </div>
            )}
            {(liveStats.busPenalty ?? 0) > 0 && (
              <div className="stat-row stat-sub status-err">
                <span>&nbsp;&nbsp;Depot Bus Penalty</span>
                <span>{liveStats.busPenalty}</span>
              </div>
            )}
            {(liveStats.waterPenalty ?? 0) > 0 && (
              <div className="stat-row stat-sub status-err">
                <span>&nbsp;&nbsp;Water Entry Penalty</span>
                <span>{liveStats.waterPenalty}</span>
              </div>
            )}
            {(liveStats.conduitPenalty ?? 0) > 0 && (
              <div className="stat-row stat-sub status-err">
                <span>&nbsp;&nbsp;Conduit Penalty</span>
                <span>{liveStats.conduitPenalty}</span>
              </div>
            )}
          </>
        )}
        <div className="stat-divider" />
        <div className="stat-row stat-sub">
          <span>Nodes | Nets</span>
          <span>
            {session.nodes.length} | {session.nets.length}
          </span>
        </div>
      </div>
    </div>
  );
}
