import type { RegionMode } from './types';

export type StarterPresetId = 'valley_starter' | 'valley_dual_line' | 'wolong_fluid';

export interface StarterPreset {
  id: StarterPresetId;
  region: RegionMode;
  layout: {
    nodes: Array<{
      id: number;
      typeId: string;
      baseW: number;
      baseH: number;
      x: number;
      y: number;
      rotation: number;
      recipeId: string;
      connectedNodeIds: number[];
    }>;
    nets: Array<{
      srcId: number;
      dstId: number;
      itemId: string;
      srcPortIdx: number;
      dstPortIdx: number;
      transport?: 'conveyor' | 'pipe' | 'conduit';
    }>;
    ioLines: {
      enabled: boolean;
      region?: RegionMode;
      lengths: number[];
      waterSides?: [boolean, boolean, boolean, boolean];
    };
    optimizerState: {
      hasState: true;
      currentState: {
        gridWidth: number;
        gridHeight: number;
      };
    };
  };
}

export const STARTER_PRESETS: readonly StarterPreset[] = [
  {
    id: 'valley_starter',
    region: 'valley_iv',
    layout: {
      nodes: [
        { id: 0, typeId: 'ITEM_PORT_UNLOADER_1', baseW: 3, baseH: 1, x: 1, y: 0, rotation: 0, recipeId: '', connectedNodeIds: [1] },
        { id: 1, typeId: 'ITEM_PORT_FURNANCE_1', baseW: 3, baseH: 3, x: 1, y: 4, rotation: 0, recipeId: '', connectedNodeIds: [0, 2] },
        { id: 2, typeId: 'ITEM_LOG_SPLITTER', baseW: 1, baseH: 1, x: 5, y: 7, rotation: 0, recipeId: '', connectedNodeIds: [1, 3, 4] },
        { id: 3, typeId: 'ITEM_PORT_GRINDER_1', baseW: 3, baseH: 3, x: 2, y: 10, rotation: 0, recipeId: '', connectedNodeIds: [2] },
        { id: 4, typeId: 'ITEM_PORT_SHAPER_1', baseW: 3, baseH: 3, x: 9, y: 10, rotation: 0, recipeId: '', connectedNodeIds: [2, 5] },
        { id: 5, typeId: 'ITEM_PORT_LOADER_1', baseW: 3, baseH: 1, x: 11, y: 0, rotation: 180, recipeId: '', connectedNodeIds: [4] },
        { id: 6, typeId: 'ITEM_PORT_POWER_DIFFUSER_1', baseW: 2, baseH: 2, x: 7, y: 6, rotation: 0, recipeId: '', connectedNodeIds: [] },
      ],
      nets: [
        { srcId: 0, dstId: 1, itemId: 'manual_link', srcPortIdx: 0, dstPortIdx: 0 },
        { srcId: 1, dstId: 2, itemId: 'manual_link', srcPortIdx: 0, dstPortIdx: 0 },
        { srcId: 2, dstId: 3, itemId: 'manual_link', srcPortIdx: 0, dstPortIdx: 0 },
        { srcId: 2, dstId: 4, itemId: 'manual_link', srcPortIdx: 1, dstPortIdx: 0 },
        { srcId: 4, dstId: 5, itemId: 'manual_link', srcPortIdx: 0, dstPortIdx: 0 },
      ],
      ioLines: { enabled: true, region: 'valley_iv', lengths: [0, 20, 0, 20, 0, 0, 0, 0, 0] },
      optimizerState: { hasState: true, currentState: { gridWidth: 22, gridHeight: 20 } },
    },
  },
  {
    id: 'valley_dual_line',
    region: 'valley_iv',
    layout: {
      nodes: [
        { id: 0, typeId: 'ITEM_PORT_UNLOADER_1', baseW: 3, baseH: 1, x: 1, y: 0, rotation: 0, recipeId: '', connectedNodeIds: [2] },
        { id: 1, typeId: 'ITEM_PORT_LOADER_1', baseW: 3, baseH: 1, x: 13, y: 0, rotation: 180, recipeId: '', connectedNodeIds: [7] },
        { id: 2, typeId: 'ITEM_PORT_FURNANCE_1', baseW: 3, baseH: 3, x: 1, y: 3, rotation: 0, recipeId: '', connectedNodeIds: [0, 3] },
        { id: 3, typeId: 'ITEM_LOG_SPLITTER', baseW: 1, baseH: 1, x: 5, y: 8, rotation: 0, recipeId: '', connectedNodeIds: [2, 4, 5] },
        { id: 4, typeId: 'ITEM_PORT_GRINDER_1', baseW: 3, baseH: 3, x: 1, y: 12, rotation: 0, recipeId: '', connectedNodeIds: [3, 6] },
        { id: 5, typeId: 'ITEM_PORT_CMPT_MC_1', baseW: 3, baseH: 3, x: 7, y: 12, rotation: 0, recipeId: '', connectedNodeIds: [3, 6] },
        { id: 6, typeId: 'ITEM_LOG_CONVERGER', baseW: 1, baseH: 1, x: 11, y: 9, rotation: 0, recipeId: '', connectedNodeIds: [4, 5, 7] },
        { id: 7, typeId: 'ITEM_PORT_FILLING_PD_MC_1', baseW: 6, baseH: 4, x: 12, y: 4, rotation: 0, recipeId: '', connectedNodeIds: [6, 1] },
        { id: 8, typeId: 'ITEM_PORT_POWER_DIFFUSER_1', baseW: 2, baseH: 2, x: 6, y: 4, rotation: 0, recipeId: '', connectedNodeIds: [] },
        { id: 9, typeId: 'ITEM_PORT_POWER_DIFFUSER_1', baseW: 2, baseH: 2, x: 14, y: 12, rotation: 0, recipeId: '', connectedNodeIds: [] },
      ],
      nets: [
        { srcId: 0, dstId: 2, itemId: 'manual_link', srcPortIdx: 0, dstPortIdx: 0 },
        { srcId: 2, dstId: 3, itemId: 'manual_link', srcPortIdx: 0, dstPortIdx: 0 },
        { srcId: 3, dstId: 4, itemId: 'manual_link', srcPortIdx: 0, dstPortIdx: 0 },
        { srcId: 3, dstId: 5, itemId: 'manual_link', srcPortIdx: 1, dstPortIdx: 0 },
        { srcId: 4, dstId: 6, itemId: 'manual_link', srcPortIdx: 0, dstPortIdx: 0 },
        { srcId: 5, dstId: 6, itemId: 'manual_link', srcPortIdx: 0, dstPortIdx: 1 },
        { srcId: 6, dstId: 7, itemId: 'manual_link', srcPortIdx: 0, dstPortIdx: 0 },
        { srcId: 7, dstId: 1, itemId: 'manual_link', srcPortIdx: 0, dstPortIdx: 0 },
      ],
      ioLines: { enabled: true, region: 'valley_iv', lengths: [0, 24, 0, 20, 0, 0, 0, 0, 0] },
      optimizerState: { hasState: true, currentState: { gridWidth: 26, gridHeight: 22 } },
    },
  },
  {
    id: 'wolong_fluid',
    region: 'wolong',
    layout: {
      nodes: [
        { id: 0, typeId: 'ITEM_PORT_PUMP_1', baseW: 3, baseH: 3, x: -3, y: 8, rotation: 0, recipeId: '', connectedNodeIds: [1] },
        { id: 1, typeId: 'ITEM_PORT_UDPIPE_LOADER_1', baseW: 3, baseH: 3, x: 1, y: 8, rotation: 0, recipeId: '', connectedNodeIds: [0, 2] },
        { id: 2, typeId: 'ITEM_PORT_UDPIPE_UNLOADER_2', baseW: 3, baseH: 5, x: 7, y: 7, rotation: 0, recipeId: '', connectedNodeIds: [1, 3] },
        { id: 3, typeId: 'ITEM_PORT_MIX_POOL_1', baseW: 5, baseH: 5, x: 13, y: 7, rotation: 0, recipeId: '', connectedNodeIds: [2, 5] },
        { id: 4, typeId: 'ITEM_PORT_LOG_HONGS_BUS_SOURCE', baseW: 4, baseH: 4, x: 13, y: 1, rotation: 0, recipeId: '', connectedNodeIds: [] },
        { id: 5, typeId: 'ITEM_PORT_UNLOADER_1', baseW: 3, baseH: 1, x: 14, y: 5, rotation: 0, recipeId: '', connectedNodeIds: [3] },
        { id: 6, typeId: 'ITEM_PORT_POWER_DIFFUSER_2', baseW: 2, baseH: 2, x: 19, y: 8, rotation: 0, recipeId: '', connectedNodeIds: [] },
      ],
      nets: [
        { srcId: 0, dstId: 1, itemId: 'ITEM_LIQUID_WATER', srcPortIdx: 0, dstPortIdx: 0, transport: 'pipe' },
        { srcId: 1, dstId: 2, itemId: 'underground_conduit', srcPortIdx: -1, dstPortIdx: -1, transport: 'conduit' },
        { srcId: 2, dstId: 3, itemId: 'ITEM_LIQUID_WATER', srcPortIdx: 0, dstPortIdx: 2, transport: 'pipe' },
        { srcId: 5, dstId: 3, itemId: 'manual_link', srcPortIdx: 0, dstPortIdx: 0, transport: 'conveyor' },
      ],
      ioLines: {
        enabled: true,
        region: 'wolong',
        waterSides: [false, false, false, true],
        lengths: [0, 0, 0, 0, 0, 0, 0, 0, 0],
      },
      optimizerState: { hasState: true, currentState: { gridWidth: 26, gridHeight: 20 } },
    },
  },
];

export function findStarterPreset(id: string): StarterPreset | undefined {
  return STARTER_PRESETS.find((preset) => preset.id === id);
}
