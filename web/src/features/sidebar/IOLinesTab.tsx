import {
  UI_MESSAGES,
  type CatalogConstants,
  type FacilityNode,
  type IOLineConfig,
  type Language,
  type LogicNet,
  type OptimizerDefaults,
  type RegionMode,
  type WolongConfigUpdate,
} from '@/domain';

export interface IOLinesTabProps {
  lang: Language;
  ioLines: IOLineConfig;
  defaults: OptimizerDefaults;
  constants: CatalogConstants;
  nodes: FacilityNode[];
  nets: LogicNet[];
  disabled: boolean;
  onChange: (patch: { northLen?: number; westLen?: number }) => void;
  onRegionChange: (region: RegionMode) => void;
  onWolongConfigChange: (config: WolongConfigUpdate) => void;
}

const DIR_N = 1;
const DIR_W = 3;
const VALLEY_FUNCTIONAL = [false, true, false, true, false, false, false, false, false];
// Map compass grid indices -> waterSides index [N=0, E=1, S=2, W=3]
const WOLONG_WATER_IDX: Record<number, number> = { 1: 0, 5: 1, 7: 2, 3: 3 };

export function IOLinesTab({
  lang,
  ioLines,
  defaults,
  constants,
  nodes,
  nets,
  disabled,
  onChange,
  onRegionChange,
  onWolongConfigChange,
}: IOLinesTabProps) {
  const t = UI_MESSAGES[lang];
  const isWolong = ioLines.region === 'wolong';
  const northLen = ioLines.lengths[DIR_N] ?? 0;
  const westLen = ioLines.lengths[DIR_W] ?? 0;
  const waterSides = ioLines.waterSides ?? [false, false, false, false];

  const toggleWaterSide = (sideIdx: number) => {
    if (disabled) return;
    const next: [boolean, boolean, boolean, boolean] = [
      waterSides[0],
      waterSides[1],
      waterSides[2],
      waterSides[3],
    ];
    next[sideIdx] = !next[sideIdx];
    onWolongConfigChange({
      waterSides: next,
      maxBusPorts: ioLines.maxBusPorts,
      maxBusSections: ioLines.maxBusSections,
    });
  };

  const busPorts = nodes.filter((n) => n.typeId === constants.depotBusPortId).length;
  const busSections = nodes.filter((n) => n.typeId === constants.depotBusSectionId).length;
  const conduitLinks = nets.filter((net) => net.transport === 'conduit').length;
  const activeWaterLabel =
    t.waterSideNames.filter((_, idx) => waterSides[idx]).join(', ') || t.noneLabel;

  return (
    <div className="tab-body">
      <div className="section-label">{t.sectionRegionMode}</div>
      <div className="region-toggle" role="radiogroup" aria-label={t.sectionRegionMode}>
        <button
          type="button"
          className={`region-btn${!isWolong ? ' is-active' : ''}`}
          disabled={disabled}
          onClick={() => onRegionChange('valley_iv')}
        >
          {t.regionValleyLabel}
        </button>
        <button
          type="button"
          className={`region-btn${isWolong ? ' is-active' : ''}`}
          disabled={disabled}
          onClick={() => onRegionChange('wolong')}
        >
          {t.regionWolongLabel}
        </button>
      </div>

      {!isWolong ? (
        <>
          <div className="section-label">{t.sectionDirectionGrid}</div>
          <p className="hint-text">{t.valleyActiveDirectionsHint}</p>

          <div className="compass-grid" aria-label={t.ioLineDirectionsAria}>
            {t.compassLabels.map((label, idx) => {
              const functional = VALLEY_FUNCTIONAL[idx];
              const active = functional && (ioLines.lengths[idx] ?? 0) > 0;
              return (
                <div
                  key={label + idx}
                  className={`compass-cell${functional ? ' is-functional' : ''}${active ? ' is-active' : ''}`}
                >
                  {label}
                </div>
              );
            })}
          </div>

          <div className="section-label">{t.sectionLineLengths}</div>

          <label className="slider-row">
            <span className="slider-header">
              <span>{t.northLength}</span>
              <span className="mono">{northLen}</span>
            </span>
            <input
              type="range"
              min={defaults.minIOLength}
              max={defaults.maxIOLength}
              step={1}
              disabled={disabled}
              value={northLen}
              onChange={(e) => onChange({ northLen: Number(e.target.value) })}
            />
          </label>

          <label className="slider-row">
            <span className="slider-header">
              <span>{t.westLength}</span>
              <span className="mono">{westLen}</span>
            </span>
            <input
              type="range"
              min={defaults.minIOLength}
              max={defaults.maxIOLength}
              step={1}
              disabled={disabled}
              value={westLen}
              onChange={(e) => onChange({ westLen: Number(e.target.value) })}
            />
          </label>

          <div className="io-summary mono">{t.ioLengthsSummary(northLen, westLen)}</div>
        </>
      ) : (
        <>
          <div className="section-label">{t.sectionWaterEntrySides}</div>
          <p className="hint-text">{t.waterEntrySidesHint}</p>

          <div className="compass-grid" aria-label={t.wolongWaterSidesAria}>
            {t.compassLabels.map((label, idx) => {
              const sideIdx = WOLONG_WATER_IDX[idx];
              if (sideIdx === undefined) {
                return (
                  <div key={label + idx} className="compass-cell">
                    {label}
                  </div>
                );
              }
              const active = Boolean(waterSides[sideIdx]);
              return (
                <button
                  key={label + idx}
                  type="button"
                  disabled={disabled}
                  className={`compass-cell compass-btn is-functional${active ? ' is-active' : ''}`}
                  onClick={() => toggleWaterSide(sideIdx)}
                  title={t.toggleWaterSideTooltip(label)}
                >
                  {label}
                </button>
              );
            })}
          </div>

          <div className="io-summary mono">{t.waterSidesSummary(activeWaterLabel)}</div>

          <div className="section-label">{t.sectionWolongRules}</div>
          <div className="stats-table mono">
            <div className="stat-row stat-sub">
              <span>{t.depotBusPorts}</span>
              <span>
                {busPorts} / {ioLines.maxBusPorts > 0 ? ioLines.maxBusPorts : '∞'}
              </span>
            </div>
            <div className="stat-row stat-sub">
              <span>{t.depotBusSections}</span>
              <span>
                {busSections} / {ioLines.maxBusSections > 0 ? ioLines.maxBusSections : '∞'}
              </span>
            </div>
            <div className="stat-row stat-sub">
              <span>{t.undergroundConduits}</span>
              <span>{t.conduitMaxRange(conduitLinks, constants.udPipeMaxDistance)}</span>
            </div>
          </div>
          <p className="hint-text">{t.wolongRulesHint}</p>
        </>
      )}

      {disabled && <p className="hint-text">{t.stopToModifyIOHint}</p>}
    </div>
  );
}
