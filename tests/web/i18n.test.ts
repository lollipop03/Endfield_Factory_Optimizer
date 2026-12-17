import { describe, expect, it } from 'vitest';
import {
  detectInitialLanguage,
  getFacilityName,
  getFacilityNameById,
  getItemName,
  LANGUAGE_STORAGE_KEY,
  persistLanguage,
  SUPPORTED_LANGUAGES,
  UI_MESSAGES,
  type CatalogLocales,
  type FacilityType,
} from '@/domain';

const SAMPLE_LOCALES: CatalogLocales = {
  en: {
    facilities: {
      ITEM_PORT_FURNANCE_1: 'Refining Unit',
      ITEM_PORT_GRINDER_1: 'Shredding Unit',
    },
    items: {
      ITEM_ORIGINIUM_ORE: 'Originium Ore',
    },
  },
  ko: {
    facilities: {
      ITEM_PORT_FURNANCE_1: '정련로',
    },
    items: {
      ITEM_ORIGINIUM_ORE: '오리지늄 광물',
    },
  },
  ja: {
    facilities: {
      ITEM_PORT_FURNANCE_1: '精錬炉',
    },
    items: {
      ITEM_ORIGINIUM_ORE: '源石鉱物',
    },
  },
  'zh-Hans': {
    facilities: {
      ITEM_PORT_FURNANCE_1: '精炼炉',
    },
    items: {
      ITEM_ORIGINIUM_ORE: '源矿',
    },
  },
  'zh-Hant': {
    facilities: {
      ITEM_PORT_FURNANCE_1: '精煉爐',
    },
    items: {
      ITEM_ORIGINIUM_ORE: '源礦',
    },
  },
};

function makeFacility(id: string, displayName: string): FacilityType {
  return {
    id,
    displayName,
    powerConsumption: 5,
    powerSupplyReach: 0,
    tier: 1,
    gridW: 3,
    gridH: 3,
    wolongOnly: false,
    inputPorts: [],
    outputPorts: [],
    conveyorInputPorts: [],
    conveyorOutputPorts: [],
    waterPipeInputPorts: [],
    waterPipeOutputPorts: [],
  };
}

describe('domain/i18n', () => {
  it('detects initial language from storage, navigator, or default English', () => {
    const store = new Map<string, string>();
    const storage = {
      getItem: (key: string) => store.get(key) ?? null,
      setItem: (key: string, val: string) => {
        store.set(key, val);
      },
    };

    expect(detectInitialLanguage(storage, 'en-US')).toBe('en');
    expect(detectInitialLanguage(storage, 'ko-KR')).toBe('ko');
    expect(detectInitialLanguage(storage, 'ja-JP')).toBe('ja');
    expect(detectInitialLanguage(storage, 'zh-CN')).toBe('zh-Hans');
    expect(detectInitialLanguage(storage, 'zh-SG')).toBe('zh-Hans');
    expect(detectInitialLanguage(storage, 'zh-TW')).toBe('zh-Hant');
    expect(detectInitialLanguage(storage, 'zh-HK')).toBe('zh-Hant');
    expect(detectInitialLanguage(storage, 'zh-Hant')).toBe('zh-Hant');
    expect(detectInitialLanguage(storage, 'fr-FR')).toBe('en');

    persistLanguage('ja', storage);
    expect(store.get(LANGUAGE_STORAGE_KEY)).toBe('ja');
    expect(detectInitialLanguage(storage, 'en-US')).toBe('ja');

    // Invalid stored value falls back to navigator language
    store.set(LANGUAGE_STORAGE_KEY, 'invalid');
    expect(detectInitialLanguage(storage, 'ko')).toBe('ko');
    expect(detectInitialLanguage(storage, 'fr-FR')).toBe('en');
  });

  it('resolves facility and item names with uppercase ID normalization and fallbacks', () => {
    const refining = makeFacility('ITEM_PORT_FURNANCE_1', 'Refining Unit');
    const grinder = makeFacility('ITEM_PORT_GRINDER_1', 'Shredding Unit');
    const custom = makeFacility('ITEM_CUSTOM_UNIT', 'Custom Machine');
    const facilityMap = new Map<string, FacilityType>([
      [refining.id, refining],
      [grinder.id, grinder],
      [custom.id, custom],
    ]);

    expect(getFacilityName(refining, 'ko', SAMPLE_LOCALES)).toBe('정련로');
    expect(getFacilityName(refining, 'ja', SAMPLE_LOCALES)).toBe('精錬炉');
    expect(getFacilityName(refining, 'zh-Hans', SAMPLE_LOCALES)).toBe('精炼炉');
    expect(getFacilityName(refining, 'zh-Hant', SAMPLE_LOCALES)).toBe('精煉爐');
    expect(getFacilityName(refining, 'en', SAMPLE_LOCALES)).toBe('Refining Unit');
    // Missing Korean entry falls back to English locale
    expect(getFacilityName(grinder, 'ko', SAMPLE_LOCALES)).toBe('Shredding Unit');
    // Missing in all locales falls back to FacilityType.displayName
    expect(getFacilityName(custom, 'ko', SAMPLE_LOCALES)).toBe('Custom Machine');

    // Lowercase IDs normalize to uppercase before lookup
    expect(getFacilityNameById('item_port_furnance_1', 'ko', facilityMap, SAMPLE_LOCALES)).toBe('정련로');
    expect(getFacilityNameById('UNKNOWN_ID', 'ko', facilityMap, SAMPLE_LOCALES)).toBe('UNKNOWN_ID');

    expect(getItemName('ITEM_ORIGINIUM_ORE', 'ko', SAMPLE_LOCALES)).toBe('오리지늄 광물');
    expect(getItemName('item_originium_ore', 'en', SAMPLE_LOCALES)).toBe('Originium Ore');
    expect(getItemName('UNKNOWN_ITEM', 'ko', SAMPLE_LOCALES)).toBe('UNKNOWN_ITEM');
  });

  it('keeps UI_MESSAGES complete and non-empty across all supported languages', () => {
    const enKeys = Object.keys(UI_MESSAGES.en).sort();
    for (const lang of SUPPORTED_LANGUAGES) {
      const dict = UI_MESSAGES[lang];
      expect(Object.keys(dict).sort()).toEqual(enKeys);
      for (const value of Object.values(dict)) {
        if (typeof value === 'string') {
          expect(value.trim().length).toBeGreaterThan(0);
        } else if (Array.isArray(value)) {
          expect(value.length).toBeGreaterThan(0);
          for (const item of value) {
            expect(String(item).trim().length).toBeGreaterThan(0);
          }
        }
      }
      expect(dict.pinFacility.trim().length).toBeGreaterThan(0);
      expect(dict.unpinFacility.trim().length).toBeGreaterThan(0);
      expect(dict.pinFacilityTooltip.trim().length).toBeGreaterThan(0);
      expect(dict.unpinFacilityTooltip.trim().length).toBeGreaterThan(0);
      expect(dict.autoManagePylons.trim().length).toBeGreaterThan(0);
      expect(dict.autoManagePylonsTooltip.trim().length).toBeGreaterThan(0);
      expect(dict.canvasHudHint).toContain('P');
      expect(dict.formatStatusNote({ kind: 'loaded', filename: 'a.json', nodes: 2, nets: 1 })).toContain('a.json');
      expect(dict.formatStatusNote({ kind: 'parseFailed', filename: 'bad.json' })).toContain('bad.json');
      expect(dict.formatStatusNote({ kind: 'exported' }).length).toBeGreaterThan(0);
      expect(dict.formatStatusNote({ kind: 'exportFailed' }).length).toBeGreaterThan(0);
      expect(dict.formatStatusNote({ kind: 'cleared' }).length).toBeGreaterThan(0);
      expect(dict.diagnosticsSummary(2)).toContain('2');
      for (const label of Object.values(dict.diagnosticLabels)) {
        expect(label.trim().length).toBeGreaterThan(0);
      }
      for (const hint of Object.values(dict.diagnosticHints)) {
        expect(hint.trim().length).toBeGreaterThan(0);
      }
      expect(dict.portLegendTitle.trim().length).toBeGreaterThan(0);
      expect(dict.portLegendToggleTooltip.trim().length).toBeGreaterThan(0);
      expect(dict.portLegendBeltOut.trim().length).toBeGreaterThan(0);
      expect(dict.portLegendBeltOutDesc.trim().length).toBeGreaterThan(0);
      expect(dict.portLegendBeltIn.trim().length).toBeGreaterThan(0);
      expect(dict.portLegendBeltInDesc.trim().length).toBeGreaterThan(0);
      expect(dict.portLegendPipeOut.trim().length).toBeGreaterThan(0);
      expect(dict.portLegendPipeOutDesc.trim().length).toBeGreaterThan(0);
      expect(dict.portLegendPipeIn.trim().length).toBeGreaterThan(0);
      expect(dict.portLegendPipeInDesc.trim().length).toBeGreaterThan(0);
      expect(dict.portLegendConduitIn.trim().length).toBeGreaterThan(0);
      expect(dict.portLegendConduitInDesc.trim().length).toBeGreaterThan(0);
      expect(dict.portLegendConduitOut.trim().length).toBeGreaterThan(0);
      expect(dict.portLegendConduitOutDesc.trim().length).toBeGreaterThan(0);
      expect(dict.portLegendConnectHint.trim().length).toBeGreaterThan(0);
      expect(dict.footerUnofficialTag.trim().length).toBeGreaterThan(0);
      expect(dict.footerAboutButton.trim().length).toBeGreaterThan(0);
      expect(dict.aboutDisclaimerBody).toContain('Hypergryph');
      expect(dict.aboutDisclaimerBody).toContain('Gryphline');
      expect(dict.aboutWarningBody.trim().length).toBeGreaterThan(0);
      expect(dict.aboutCreditStackNote).toContain('Vales-Alonso et al. (2003)');
      expect(dict.startMTSATooltipUnsupported).toContain('SharedArrayBuffer');
      expect(dict.startMTSATooltipUnsupported).not.toContain('-DENABLE_WASM_THREADS=ON');
    }
  });
});
