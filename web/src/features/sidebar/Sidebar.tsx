import { forwardRef, useState } from 'react';
import {
  LANGUAGE_LABELS,
  SUPPORTED_LANGUAGES,
  UI_MESSAGES,
  type Catalog,
  type Language,
  type OptimizerOptions,
  type OptimizerStats,
  type RegionMode,
  type SessionState,
  type StarterPresetId,
  type WolongConfigUpdate,
} from '@/domain';
import { FacilitiesTab } from './FacilitiesTab';
import { IOLinesTab } from './IOLinesTab';
import { ControlsTab } from './ControlsTab';
import { AboutModal } from './AboutModal';

type TabId = 'facilities' | 'io' | 'controls';

export interface SidebarProps {
  lang: Language;
  onLanguageChange: (lang: Language) => void;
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
  onStartFacilityDrag: (typeId: string) => void;
  onEndFacilityDrag: () => void;
  onQuickAddFacility: (typeId: string) => void;
  onIOLinesChange: (patch: { northLen?: number; westLen?: number }) => void;
  onRegionChange: (region: RegionMode) => void;
  onWolongConfigChange: (config: WolongConfigUpdate) => void;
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

export const Sidebar = forwardRef<HTMLElement, SidebarProps>(function Sidebar(props, ref) {
  const [activeTab, setActiveTab] = useState<TabId>('controls');
  const [aboutOpen, setAboutOpen] = useState(false);
  const optimizing = props.liveStats.isOptimizing;
  const isWolong = props.session.ioLines.region === 'wolong';
  const t = UI_MESSAGES[props.lang];

  return (
    <aside ref={ref} className="sidebar">
      <header className="sidebar-header">
        <span className="sidebar-title" title={t.appTitle}>
          {t.appTitle}
        </span>
        <div className="sidebar-header-actions">
          <span className="sidebar-badge">
            {isWolong ? t.regionWolongBadge : t.regionValleyBadge}
          </span>
          <select
            className="lang-select"
            aria-label={t.languageAriaLabel}
            value={props.lang}
            onChange={(e) => props.onLanguageChange(e.target.value as Language)}
          >
            {SUPPORTED_LANGUAGES.map((code) => (
              <option key={code} value={code}>
                {LANGUAGE_LABELS[code]}
              </option>
            ))}
          </select>
        </div>
      </header>

      <nav className="tab-bar" role="tablist">
        <button
          type="button"
          role="tab"
          aria-selected={activeTab === 'facilities'}
          className={`tab-btn${activeTab === 'facilities' ? ' is-active' : ''}`}
          onClick={() => setActiveTab('facilities')}
        >
          {t.tabFacilities}
        </button>
        <button
          type="button"
          role="tab"
          aria-selected={activeTab === 'io'}
          className={`tab-btn${activeTab === 'io' ? ' is-active' : ''}`}
          onClick={() => setActiveTab('io')}
        >
          {t.tabRegionIO}
        </button>
        <button
          type="button"
          role="tab"
          aria-selected={activeTab === 'controls'}
          className={`tab-btn${activeTab === 'controls' ? ' is-active' : ''}`}
          onClick={() => setActiveTab('controls')}
        >
          {t.tabControls}
        </button>
      </nav>

      <div className="sidebar-content">
        {activeTab === 'facilities' && (
          <FacilitiesTab
            lang={props.lang}
            locales={props.catalog.locales}
            facilities={props.catalog.facilities}
            region={props.session.ioLines.region}
            disabled={optimizing || props.isRefining}
            onStartDrag={props.onStartFacilityDrag}
            onEndDrag={props.onEndFacilityDrag}
            onQuickAdd={props.onQuickAddFacility}
          />
        )}
        {activeTab === 'io' && (
          <IOLinesTab
            lang={props.lang}
            ioLines={props.session.ioLines}
            defaults={props.catalog.defaults}
            constants={props.catalog.constants}
            nodes={props.session.nodes}
            nets={props.session.nets}
            disabled={optimizing || props.isRefining}
            onChange={props.onIOLinesChange}
            onRegionChange={props.onRegionChange}
            onWolongConfigChange={props.onWolongConfigChange}
          />
        )}
        {activeTab === 'controls' && (
          <ControlsTab
            lang={props.lang}
            catalog={props.catalog}
            session={props.session}
            liveStats={props.liveStats}
            liveGrid={props.liveGrid}
            isStale={props.isStale}
            stepsPerBatch={props.stepsPerBatch}
            threadCount={props.threadCount}
            maxThreads={props.maxThreads}
            statusNote={props.statusNote}
            isRefining={props.isRefining}
            remoteRefineError={props.remoteRefineError}
            onRemoteRefine={props.onRemoteRefine}
            onImportJson={props.onImportJson}
            onExportJson={props.onExportJson}
            onExportPng={props.onExportPng}
            onShareLink={props.onShareLink}
            onLoadPreset={props.onLoadPreset}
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

      <footer className="sidebar-footer">
        <span className="sidebar-footer-tag">{t.footerUnofficialTag}</span>
        <button
          type="button"
          className="footer-link-btn"
          onClick={() => setAboutOpen(true)}
        >
          {t.footerAboutButton}
        </button>
      </footer>

      {aboutOpen && <AboutModal lang={props.lang} onClose={() => setAboutOpen(false)} />}
    </aside>
  );
});
