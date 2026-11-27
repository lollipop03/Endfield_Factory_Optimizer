import type { IOLineConfig, OptimizerDefaults } from '../types/optimizer';

export interface IOLinesTabProps {
  ioLines: IOLineConfig;
  defaults: OptimizerDefaults;
  disabled: boolean;
  onChange: (patch: { northLen?: number; westLen?: number }) => void;
}

const DIR_N = 1;
const DIR_W = 3;
const COMPASS_LABELS = ['NW', 'N', 'NE', 'W', '·', 'E', 'SW', 'S', 'SE'];
const COMPASS_FUNCTIONAL = [false, true, false, true, false, false, false, false, false];

export function IOLinesTab({ ioLines, defaults, disabled, onChange }: IOLinesTabProps) {
  const northLen = ioLines.lengths[DIR_N] ?? 0;
  const westLen = ioLines.lengths[DIR_W] ?? 0;

  return (
    <div className="tab-body">
      <div className="section-label">Direction Grid</div>
      <p className="hint-text">Active directions: North (N) and West (W)</p>

      <div className="compass-grid" aria-label="IO Line Directions">
        {COMPASS_LABELS.map((label, idx) => {
          const functional = COMPASS_FUNCTIONAL[idx];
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

      {disabled && (
        <p className="hint-text">Stop optimization to modify Valley IV IO line lengths.</p>
      )}
    </div>
  );
}
