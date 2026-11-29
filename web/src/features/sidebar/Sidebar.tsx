import { forwardRef, useState } from 'react';
import type {
  Catalog,
  OptimizerOptions,
  OptimizerStats,
  RegionMode,
  SessionState,
  WolongConfigUpdate,
} from '@/domain';
import { FacilitiesTab } from './FacilitiesTab';
import { IOLinesTab } from './IOLinesTab';
import { ControlsTab } from './ControlsTab';

type TabId = 'facilities' | 'io' | 'controls';

export interface SidebarProps {
  catalog: Catalog;
  session: SessionState;
  liveStats: OptimizerStats;
  liveGrid: { width: number; height: number };
  isStale: boolean;
  stepsPerBatch: number;
  threadCount: number;
  statusNote: string | null;
  onStartFacilityDrag: (typeId: string) => void;
  onEndFacilityDrag: () => void;
  onQuickAddFacility: (typeId: string) => void;
  onIOLinesChange: (patch: { northLen?: number; westLen?: number }) => void;
  onRegionChange: (region: RegionMode) => void;
  onWolongConfigChange: (config: WolongConfigUpdate) => void;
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

export const Sidebar = forwardRef<HTMLElement, SidebarProps>(function Sidebar(props, ref) {
  const [activeTab, setActiveTab] = useState<TabId>('controls');
  const optimizing = props.liveStats.isOptimizing;
  const isWolong = props.session.ioLines.region === 'wolong';

  return (
    <aside ref={ref} className="sidebar">
      <header className="sidebar-header">
        <span className="sidebar-title">Endfield Factory Optimizer</span>
        <span className="sidebar-badge">{isWolong ? 'WOLONG' : 'VALLEY IV'}</span>
      </header>

      <nav className="tab-bar" role="tablist">
        <button
          type="button"
          role="tab"
          aria-selected={activeTab === 'facilities'}
          className={`tab-btn${activeTab === 'facilities' ? ' is-active' : ''}`}
          onClick={() => setActiveTab('facilities')}
        >
          Facilities
        </button>
        <button
          type="button"
          role="tab"
          aria-selected={activeTab === 'io'}
          className={`tab-btn${activeTab === 'io' ? ' is-active' : ''}`}
          onClick={() => setActiveTab('io')}
        >
          Region / IO
        </button>
        <button
          type="button"
          role="tab"
          aria-selected={activeTab === 'controls'}
          className={`tab-btn${activeTab === 'controls' ? ' is-active' : ''}`}
          onClick={() => setActiveTab('controls')}
        >
          Controls
        </button>
      </nav>

      <div className="sidebar-content">
        {activeTab === 'facilities' && (
          <FacilitiesTab
            facilities={props.catalog.facilities}
            region={props.session.ioLines.region}
            disabled={optimizing}
            onStartDrag={props.onStartFacilityDrag}
            onEndDrag={props.onEndFacilityDrag}
            onQuickAdd={props.onQuickAddFacility}
          />
        )}
        {activeTab === 'io' && (
          <IOLinesTab
            ioLines={props.session.ioLines}
            defaults={props.catalog.defaults}
            constants={props.catalog.constants}
            nodes={props.session.nodes}
            nets={props.session.nets}
            disabled={optimizing}
            onChange={props.onIOLinesChange}
            onRegionChange={props.onRegionChange}
            onWolongConfigChange={props.onWolongConfigChange}
          />
        )}
        {activeTab === 'controls' && (
          <ControlsTab
            catalog={props.catalog}
            session={props.session}
            liveStats={props.liveStats}
            liveGrid={props.liveGrid}
            isStale={props.isStale}
            stepsPerBatch={props.stepsPerBatch}
            threadCount={props.threadCount}
            statusNote={props.statusNote}
            onImportJson={props.onImportJson}
            onExportJson={props.onExportJson}
            onClearLayout={props.onClearLayout}
            onGridChange={props.onGridChange}
            onOptionsChange={props.onOptionsChange}
            onStepsPerBatchChange={props.onStepsPerBatchChange}
            onThreadCountChange={props.onThreadCountChange}
            onStartSingleThread={props.onStartSingleThread}
            onStartParallel={props.onStartParallel}
            onStop={props.onStop}
            onUndo={props.onUndo}
            onReset={props.onReset}
            onApplyBestValid={props.onApplyBestValid}
          />
        )}
      </div>
    </aside>
  );
});
