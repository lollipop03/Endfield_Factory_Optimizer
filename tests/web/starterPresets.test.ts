import { describe, expect, it } from 'vitest';
import facilitiesData from '../../data/facilities.json';
import itemsData from '../../data/items.json';
import recipesData from '../../data/recipes.json';
import {
  decodeLayoutFromShareHash,
  encodeLayoutToShareHash,
  findStarterPreset,
  STARTER_PRESETS,
  SUPPORTED_LANGUAGES,
  UI_MESSAGES,
} from '@/domain';
import { FACILITY_IMAGE_IDS } from '@/features/canvas/facilityImages';

const facilityById = new Map(facilitiesData.map((f) => [f.id, f]));
const recipeById = new Map(recipesData.map((r) => [r.id, r]));
const itemById = new Map(itemsData.map((it) => [it.id, it]));

describe('domain/starterPresets', () => {
  it('defines recipe-verified starter and large AIC presets for both Valley IV and Wolong', async () => {
    expect(STARTER_PRESETS.length).toBeGreaterThanOrEqual(6);
    const regions = new Set(STARTER_PRESETS.map((p) => p.region));
    expect(regions.has('valley_iv')).toBe(true);
    expect(regions.has('wolong')).toBe(true);

    expect(
      STARTER_PRESETS.some((p) => p.region === 'valley_iv' && p.layout.nodes.length >= 50),
    ).toBe(true);
    expect(
      STARTER_PRESETS.some((p) => p.region === 'wolong' && p.layout.nodes.length >= 50),
    ).toBe(true);

    for (const preset of STARTER_PRESETS) {
      expect(findStarterPreset(preset.id)).toBe(preset);
      const { nodes, nets, ioLines, optimizerState } = preset.layout;
      expect(nodes.length).toBeGreaterThan(0);
      expect(nets.length).toBeGreaterThan(0);
      expect(optimizerState.hasState).toBe(true);
      expect(optimizerState.currentState.gridWidth).toBeGreaterThan(0);
      expect(optimizerState.currentState.gridHeight).toBeGreaterThan(0);
      expect(ioLines.region).toBe(preset.region);

      const nodeById = new Map<number, (typeof nodes)[number]>();
      let recipeNodeCount = 0;
      for (const n of nodes) {
        expect(nodeById.has(n.id)).toBe(false);
        nodeById.set(n.id, n);
        expect(FACILITY_IMAGE_IDS.has(n.typeId)).toBe(true);

        const fac = facilityById.get(n.typeId);
        expect(fac).toBeDefined();
        expect(n.baseW).toBe(fac!.gridW);
        expect(n.baseH).toBe(fac!.gridH);
        if (preset.region === 'valley_iv') {
          expect(Boolean(fac!.wolongOnly)).toBe(false);
        }
        if (n.typeId === 'ITEM_PORT_SP_HUB_1' || n.typeId === 'ITEM_PORT_SP_SUB_HUB_1') {
          expect(Boolean(n.pinned)).toBe(false);
        }

        if (n.recipeId) {
          recipeNodeCount++;
          const recipe = recipeById.get(n.recipeId);
          expect(recipe).toBeDefined();
          expect(recipe!.facilityId).toBe(n.typeId);
        }
      }
      expect(recipeNodeCount).toBeGreaterThan(0);

      for (const net of nets) {
        const src = nodeById.get(net.srcId);
        const dst = nodeById.get(net.dstId);
        expect(src).toBeDefined();
        expect(dst).toBeDefined();
        expect(net.srcId).not.toBe(net.dstId);
        expect(net.itemId).not.toBe('manual_link');
        expect(net.itemId).not.toBe('manual_pipe_link');

        if (net.transport === 'conduit') {
          expect(net.itemId).toBe('underground_conduit');
          continue;
        }

        const item = itemById.get(net.itemId);
        expect(item).toBeDefined();
        const isPiped = Boolean(item!.isLiquid || item!.isGas);
        const transport = net.transport ?? (isPiped ? 'pipe' : 'conveyor');
        expect(transport === 'pipe').toBe(isPiped);

        const srcFac = facilityById.get(src!.typeId)!;
        const dstFac = facilityById.get(dst!.typeId)!;
        const srcPorts = [
          ...('conveyorOutputPorts' in srcFac && srcFac.conveyorOutputPorts
            ? srcFac.conveyorOutputPorts.map(() => 'conveyor')
            : []),
          ...('waterPipeOutputPorts' in srcFac && srcFac.waterPipeOutputPorts
            ? srcFac.waterPipeOutputPorts.map(() => 'pipe')
            : []),
        ];
        const dstPorts = [
          ...('conveyorInputPorts' in dstFac && dstFac.conveyorInputPorts
            ? dstFac.conveyorInputPorts.map(() => 'conveyor')
            : []),
          ...('waterPipeInputPorts' in dstFac && dstFac.waterPipeInputPorts
            ? dstFac.waterPipeInputPorts.map(() => 'pipe')
            : []),
        ];
        expect(net.srcPortIdx).toBeGreaterThanOrEqual(0);
        expect(net.srcPortIdx).toBeLessThan(srcPorts.length);
        expect(srcPorts[net.srcPortIdx]).toBe(transport);
        expect(net.dstPortIdx).toBeGreaterThanOrEqual(0);
        expect(net.dstPortIdx).toBeLessThan(dstPorts.length);
        expect(dstPorts[net.dstPortIdx]).toBe(transport);

        if (src!.recipeId) {
          const srcRecipe = recipeById.get(src!.recipeId)!;
          expect(srcRecipe.outputs.some((o) => o.itemId === net.itemId)).toBe(true);
        }
        if (dst!.recipeId) {
          const dstRecipe = recipeById.get(dst!.recipeId)!;
          expect(dstRecipe.inputs.some((inp) => inp.itemId === net.itemId)).toBe(true);
        }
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
