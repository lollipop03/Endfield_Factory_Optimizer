import { describe, expect, it } from 'vitest';
import {
  decodeLayoutFromShareHash,
  encodeLayoutToShareHash,
  findStarterPreset,
  STARTER_PRESETS,
  SUPPORTED_LANGUAGES,
  UI_MESSAGES,
} from '@/domain';
import { FACILITY_IMAGE_IDS } from '@/features/canvas/facilityImages';

describe('domain/starterPresets', () => {
  it('defines valid, self-consistent starter presets for both Valley IV and Wolong', async () => {
    expect(STARTER_PRESETS.length).toBeGreaterThanOrEqual(3);
    const regions = new Set(STARTER_PRESETS.map((p) => p.region));
    expect(regions.has('valley_iv')).toBe(true);
    expect(regions.has('wolong')).toBe(true);

    for (const preset of STARTER_PRESETS) {
      expect(findStarterPreset(preset.id)).toBe(preset);
      const { nodes, nets, optimizerState } = preset.layout;
      expect(nodes.length).toBeGreaterThan(0);
      expect(nets.length).toBeGreaterThan(0);
      expect(optimizerState.hasState).toBe(true);
      expect(optimizerState.currentState.gridWidth).toBeGreaterThan(0);
      expect(optimizerState.currentState.gridHeight).toBeGreaterThan(0);

      const nodeIds = new Set<number>();
      for (const n of nodes) {
        expect(nodeIds.has(n.id)).toBe(false);
        nodeIds.add(n.id);
        expect(FACILITY_IMAGE_IDS.has(n.typeId)).toBe(true);
      }

      for (const net of nets) {
        expect(nodeIds.has(net.srcId)).toBe(true);
        expect(nodeIds.has(net.dstId)).toBe(true);
      }

      for (const lang of SUPPORTED_LANGUAGES) {
        expect(UI_MESSAGES[lang].presetLabels[preset.id].trim().length).toBeGreaterThan(0);
      }

      // Every preset must survive URL hash share round-tripping
      const hash = await encodeLayoutToShareHash(JSON.stringify(preset.layout));
      const decoded = await decodeLayoutFromShareHash(hash);
      expect(decoded).not.toBeNull();
      expect(JSON.parse(decoded!).nodes).toHaveLength(nodes.length);
    }
  });
});
