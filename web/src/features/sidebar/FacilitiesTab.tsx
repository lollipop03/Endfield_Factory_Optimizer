import { useMemo, useState } from 'react';
import type { FacilityType, RegionMode } from '@/domain';
import { getFacilityRgb, rgba } from '@/features/canvas/colors';

export interface FacilitiesTabProps {
  facilities: FacilityType[];
  region: RegionMode;
  disabled: boolean;
  onStartDrag: (typeId: string) => void;
  onEndDrag: () => void;
  onQuickAdd: (typeId: string) => void;
}

export function FacilitiesTab({
  facilities,
  region,
  disabled,
  onStartDrag,
  onEndDrag,
  onQuickAdd,
}: FacilitiesTabProps) {
  const [query, setQuery] = useState('');

  const filtered = useMemo(() => {
    const q = query.trim().toLowerCase();
    if (!q) return facilities;
    return facilities.filter((ft) => {
      if (ft.displayName.toLowerCase().includes(q) || ft.id.toLowerCase().includes(q)) return true;
      const hasPipe =
        ft.waterPipeInputPorts.length > 0 ||
        ft.waterPipeOutputPorts.length > 0 ||
        ft.id.includes('PIPE');
      const hasBelt =
        ft.conveyorInputPorts.length > 0 ||
        ft.conveyorOutputPorts.length > 0;
      if ((q === 'pipe' || q === 'water' || q === 'fluid') && hasPipe) return true;
      if ((q === 'belt' || q === 'conveyor') && hasBelt) return true;
      if ((q === 'wolong' || q === 'wuling') && ft.wolongOnly) return true;
      return false;
    });
  }, [facilities, query]);

  return (
    <div className="tab-body">
      <p className="hint-text">
        Drag onto grid or click + to place
        {region === 'valley_iv' ? ' · Wolong facilities locked in Valley IV' : ''}
      </p>
      <input
        type="search"
        className="text-input"
        placeholder="Filter facilities..."
        value={query}
        onChange={(e) => setQuery(e.target.value)}
      />
      <div className="facility-list">
        {filtered.map((ft) => {
          const rgb = getFacilityRgb(ft.id);
          const blockedInRegion = region === 'valley_iv' && ft.wolongOnly;
          const itemDisabled = disabled || blockedInRegion;
          return (
            <div
              key={ft.id}
              className={`facility-item${itemDisabled ? ' is-disabled' : ''}`}
              draggable={!itemDisabled}
              onDragStart={(e) => {
                if (itemDisabled) return;
                e.dataTransfer.setData('text/plain', ft.id);
                e.dataTransfer.effectAllowed = 'copy';
                onStartDrag(ft.id);
              }}
              onDragEnd={onEndDrag}
              title={
                blockedInRegion
                  ? `${ft.displayName} is only available in Wolong (Wuling) mode`
                  : `${ft.displayName} (${ft.gridW}x${ft.gridH})`
              }
            >
              <span
                className="facility-swatch"
                style={{ backgroundColor: rgba(rgb, 0.85), borderColor: rgba(rgb, 1) }}
              />
              <span className="facility-name">{ft.displayName}</span>
              {ft.wolongOnly && (
                <span className={`facility-badge${blockedInRegion ? ' is-locked' : ''}`}>
                  Wolong
                </span>
              )}
              <span className="facility-meta">
                {ft.gridW}&times;{ft.gridH}
                {ft.powerConsumption > 0 ? ` · ${ft.powerConsumption}W` : ''}
                {ft.waterPipeInputPorts.length > 0 || ft.waterPipeOutputPorts.length > 0
                  ? ' · Pipe'
                  : ''}
              </span>
              <button
                type="button"
                className="icon-btn"
                disabled={itemDisabled}
                onClick={() => onQuickAdd(ft.id)}
                title={
                  blockedInRegion
                    ? 'Switch to Wolong mode in Region / IO tab'
                    : `Place ${ft.displayName}`
                }
              >
                +
              </button>
            </div>
          );
        })}
      </div>
    </div>
  );
}
