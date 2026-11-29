import type {
  CatalogConstants,
  FacilityNode,
  IOLineConfig,
  LogicNet,
  OptimizerDefaults,
  RegionMode,
  WolongConfigUpdate,
} from '@/domain';

export interface IOLinesTabProps {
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
const COMPASS_LABELS = ['NW', 'N', 'NE', 'W', '·', 'E', 'SW', 'S', 'SE'];
const VALLEY_FUNCTIONAL = [false, true, false, true, false, false, false, false, false];
// Map compass grid indices -> waterSides index [N=0, E=1, S=2, W=3]
const WOLONG_WATER_IDX: Record<number, number> = { 1: 0, 5: 1, 7: 2, 3: 3 };
const WATER_SIDE_NAMES = ['N', 'E', 'S', 'W'];

export function IOLinesTab({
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
    WATER_SIDE_NAMES.filter((_, idx) => waterSides[idx]).join(', ') || 'None';

  return (
    <div className="tab-body">
      <div className="section-label">Region Mode</div>
      <div className="region-toggle" role="radiogroup" aria-label="Region Mode">
        <button
          type="button"
          className={`region-btn${!isWolong ? ' is-active' : ''}`}
          disabled={disabled}
          onClick={() => onRegionChange('valley_iv')}
        >
          Valley IV
        </button>
        <button
          type="button"
          className={`region-btn${isWolong ? ' is-active' : ''}`}
          disabled={disabled}
          onClick={() => onRegionChange('wolong')}
        >
          Wolong (Wuling)
        </button>
      </div>

      {!isWolong ? (
        <>
          <div className="section-label">Direction Grid</div>
          <p className="hint-text">Active directions: North (N) and West (W)</p>

          <div className="compass-grid" aria-label="IO Line Directions">
            {COMPASS_LABELS.map((label, idx) => {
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

          <div className="section-label">Line Lengths</div>

          <label className="slider-row">
            <span className="slider-header">
              <span>North Length</span>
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
              <span>West Length</span>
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

          <div className="io-summary mono">
            N: {northLen} cells &nbsp;&middot;&nbsp; W: {westLen} cells
          </div>
        </>
      ) : (
        <>
          <div className="section-label">External Water Entry Sides</div>
          <p className="hint-text">
            Click N / E / S / W to select outside edges where Fluid Pumps &amp; Gas Extractors dock.
          </p>

          <div className="compass-grid" aria-label="Wolong Water Entry Sides">
            {COMPASS_LABELS.map((label, idx) => {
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
                  title={`Toggle ${label} exterior water side`}
                >
                  {label}
                </button>
              );
            })}
          </div>

          <div className="io-summary mono">Water Sides: {activeWaterLabel}</div>

          <div className="section-label">Wolong Rules</div>
          <div className="stats-table mono">
            <div className="stat-row stat-sub">
              <span>Depot Bus Ports</span>
              <span>
                {busPorts} / {ioLines.maxBusPorts > 0 ? ioLines.maxBusPorts : '∞'}
              </span>
            </div>
            <div className="stat-row stat-sub">
              <span>Depot Bus Sections</span>
              <span>
                {busSections} / {ioLines.maxBusSections > 0 ? ioLines.maxBusSections : '∞'}
              </span>
            </div>
            <div className="stat-row stat-sub">
              <span>Underground Conduits</span>
              <span>
                {conduitLinks} (max {constants.udPipeMaxDistance}m)
              </span>
            </div>
          </div>
          <p className="hint-text">
            Bus Sections activate via orthogonal edge touch from a Bus Port. Drag violet UG diamonds
            from Conduit Inlet to Outlet to link; right-click a diamond to unlink.
          </p>
        </>
      )}

      {disabled && (
        <p className="hint-text">Stop optimization to modify region or IO configuration.</p>
      )}
    </div>
  );
}
