import { useMemo, useState } from 'react';
import {
  getFacilityName,
  UI_MESSAGES,
  type CatalogLocales,
  type FacilityType,
  type Language,
  type RegionMode,
} from '@/domain';
import { getFacilityRgb, rgba } from '@/features/canvas/colors';
import { getFacilityImageUrl } from '@/features/canvas/facilityImages';

export interface FacilitiesTabProps {
  lang: Language;
  locales?: CatalogLocales;
  facilities: FacilityType[];
  region: RegionMode;
  disabled: boolean;
  onStartDrag: (typeId: string) => void;
  onEndDrag: () => void;
  onQuickAdd: (typeId: string) => void;
}

const PIPE_FILTER_KEYWORDS = new Set([
  'pipe',
  'water',
  'fluid',
  '파이프',
  '액체',
  '유체',
  '수',
  'パイプ',
  '液体',
  '水',
  '管道',
  '暗管',
  '流体',
  '流體',
]);
const BELT_FILTER_KEYWORDS = new Set([
  'belt',
  'conveyor',
  '벨트',
  '컨베이어',
  'ベルト',
  'コンベア',
  '传送带',
  '傳送帶',
  '物流',
]);
const WOLONG_FILTER_KEYWORDS = new Set(['wolong', 'wuling', '무릉', '武陵']);

export function FacilitiesTab({
  lang,
  locales,
  facilities,
  region,
  disabled,
  onStartDrag,
  onEndDrag,
  onQuickAdd,
}: FacilitiesTabProps) {
  const [query, setQuery] = useState('');
  const t = UI_MESSAGES[lang];

  const filtered = useMemo(() => {
    const q = query.trim().toLowerCase();
    if (!q) return facilities;
    return facilities.filter((ft) => {
      const localizedName = getFacilityName(ft, lang, locales).toLowerCase();
      if (
        localizedName.includes(q) ||
        ft.displayName.toLowerCase().includes(q) ||
        ft.id.toLowerCase().includes(q)
      ) {
        return true;
      }
      const hasPipe =
        ft.waterPipeInputPorts.length > 0 ||
        ft.waterPipeOutputPorts.length > 0 ||
        ft.id.includes('PIPE');
      const hasBelt =
        ft.conveyorInputPorts.length > 0 ||
        ft.conveyorOutputPorts.length > 0;
      if (PIPE_FILTER_KEYWORDS.has(q) && hasPipe) return true;
      if (BELT_FILTER_KEYWORDS.has(q) && hasBelt) return true;
      if (WOLONG_FILTER_KEYWORDS.has(q) && ft.wolongOnly) return true;
      return false;
    });
  }, [facilities, lang, locales, query]);

  return (
    <div className="tab-body">
      <p className="hint-text">
        {t.facilitiesHint}
        {region === 'valley_iv' ? t.facilitiesHintValleyLocked : ''}
      </p>
      <input
        type="search"
        className="text-input"
        placeholder={t.filterFacilitiesPlaceholder}
        value={query}
        onChange={(e) => setQuery(e.target.value)}
      />
      <div className="facility-list">
        {filtered.map((ft) => {
          const rgb = getFacilityRgb(ft.id);
          const imageUrl = getFacilityImageUrl(ft.id);
          const name = getFacilityName(ft, lang, locales);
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
                  ? t.wolongOnlyTooltip(name)
                  : t.facilitySizeTooltip(name, ft.gridW, ft.gridH)
              }
            >
              {imageUrl ? (
                <img
                  className="facility-thumb"
                  src={imageUrl}
                  alt=""
                  width={24}
                  height={24}
                  loading="lazy"
                  draggable={false}
                  style={{ borderColor: rgba(rgb, 0.72) }}
                />
              ) : (
                <span
                  className="facility-swatch"
                  style={{ backgroundColor: rgba(rgb, 0.85), borderColor: rgba(rgb, 1) }}
                />
              )}
              <span className="facility-name">{name}</span>
              {ft.wolongOnly && (
                <span className={`facility-badge${blockedInRegion ? ' is-locked' : ''}`}>
                  {t.regionWolongShort}
                </span>
              )}
              <span className="facility-meta">
                {ft.gridW}&times;{ft.gridH}
                {ft.powerConsumption > 0 ? ` · ${ft.powerConsumption}W` : ''}
                {ft.waterPipeInputPorts.length > 0 || ft.waterPipeOutputPorts.length > 0
                  ? ` · ${t.pipeMetaTag}`
                  : ''}
              </span>
              <button
                type="button"
                className="icon-btn"
                disabled={itemDisabled}
                onClick={() => onQuickAdd(ft.id)}
                title={
                  blockedInRegion
                    ? t.switchToWolongTooltip
                    : t.placeFacilityTooltip(name)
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
