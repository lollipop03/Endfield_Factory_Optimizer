import { useMemo, useState } from 'react';
import type { FacilityType } from '@/domain';
import { getFacilityRgb, rgba } from '@/features/canvas/colors';

export interface FacilitiesTabProps {
  facilities: FacilityType[];
  disabled: boolean;
  onStartDrag: (typeId: string) => void;
  onEndDrag: () => void;
  onQuickAdd: (typeId: string) => void;
}

export function FacilitiesTab({
  facilities,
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
      return false;
    });
  }, [facilities, query]);

  return (
    <div className="tab-body">
      <p className="hint-text">Drag onto grid or click + to place</p>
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
          return (
            <div
              key={ft.id}
              className={`facility-item${disabled ? ' is-disabled' : ''}`}
              draggable={!disabled}
              onDragStart={(e) => {
                if (disabled) return;
                e.dataTransfer.setData('text/plain', ft.id);
                e.dataTransfer.effectAllowed = 'copy';
                onStartDrag(ft.id);
              }}
              onDragEnd={onEndDrag}
              title={`${ft.displayName} (${ft.gridW}x${ft.gridH})`}
            >
              <span
                className="facility-swatch"
                style={{ backgroundColor: rgba(rgb, 0.85), borderColor: rgba(rgb, 1) }}
              />
              <span className="facility-name">{ft.displayName}</span>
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
                disabled={disabled}
                onClick={() => onQuickAdd(ft.id)}
                title={`Place ${ft.displayName} near grid center`}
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
