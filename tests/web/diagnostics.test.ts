import { describe, expect, it } from 'vitest';
import {
  buildNodeIssuesMap,
  getInvalidConduitNetSet,
  getIssueShortTag,
  isSevereNodeIssue,
  summarizeLayoutIssues,
  type LayoutDiagnostics,
  type SessionState,
} from '@/domain';

function makeEmptyDiagnostics(overrides: Partial<LayoutDiagnostics> = {}): LayoutDiagnostics {
  return {
    overlappingNodeIds: [],
    oobNodeIds: [],
    unpoweredNodeIds: [],
    illegalRegionNodeIds: [],
    invalidValleyIONodeIds: [],
    activeBusNodeIds: [],
    invalidBusNodeIds: [],
    invalidWaterNodeIds: [],
    invalidConduitNetIndices: [],
    ...overrides,
  };
}

function makeSessionState(overrides: Partial<SessionState> = {}): SessionState {
  return {
    grid: { width: 20, height: 20 },
    ioLines: {
      enabled: true,
      region: 'wolong',
      lengths: [0, 0, 0, 0, 0, 0, 0, 0, 0],
      waterSides: [false, false, false, true],
      maxBusPorts: 1,
      maxBusSections: 12,
    },
    nodes: [
      { id: 1, typeId: 'ITEM_PORT_FURNANCE_1', baseW: 3, baseH: 3, x: 0, y: 0, rotation: 0, recipeId: '' },
      { id: 2, typeId: 'ITEM_PORT_GRINDER_1', baseW: 3, baseH: 3, x: 1, y: 0, rotation: 0, recipeId: '' },
      { id: 3, typeId: 'ITEM_PORT_UDPIPE_LOADER_1', baseW: 2, baseH: 2, x: 5, y: 5, rotation: 0, recipeId: '' },
      { id: 4, typeId: 'ITEM_PORT_UDPIPE_UNLOADER_1', baseW: 2, baseH: 2, x: 10, y: 5, rotation: 0, recipeId: '' },
    ],
    nets: [
      { srcId: 1, dstId: 2, itemId: '', srcPortIdx: 0, dstPortIdx: 0, transport: 'conveyor' },
      { srcId: 3, dstId: 4, itemId: '', srcPortIdx: -1, dstPortIdx: -1, transport: 'conduit' },
    ],
    routedNets: [
      {
        netIdx: 0,
        success: false,
        length: 0,
        bends: 0,
        intersections: 0,
        srcPortIdx: 0,
        dstPortIdx: 0,
        transport: 'conveyor',
        path: [],
      },
      {
        netIdx: 1,
        success: true,
        length: 2,
        bends: 0,
        intersections: 0,
        srcPortIdx: -1,
        dstPortIdx: -1,
        transport: 'conduit',
        path: [
          [6, 6],
          [11, 6],
        ],
      },
    ],
    options: {
      initialTemp: 500,
      coolingRate: 0.999,
      autoShrink: true,
      enableLP: true,
      enableDynamicPorts: true,
      autoManagePylons: false,
      maxIterations: 2000,
    },
    stats: {
      temperature: 0,
      iteration: 0,
      energy: 0,
      bestEnergy: null,
      hasBest: false,
      hasBestValid: false,
      bestValidGridW: 0,
      bestValidGridH: 0,
      gridW: 20,
      gridH: 20,
      isValid: false,
      wireLen: 0,
      overlap: 6,
      oob: 0,
      unrouted: 1,
      bends: 0,
      powerPenalty: 1,
      ioLinePenalty: 0,
      isSingleThreadRunning: false,
      isParallelRunning: false,
      isOptimizing: false,
      canUndo: false,
      supportsParallel: false,
    },
    diagnostics: makeEmptyDiagnostics(),
    ...overrides,
  };
}

describe('domain/diagnostics', () => {
  it('groups per-node diagnostics in severity order without duplicates', () => {
    const diag = makeEmptyDiagnostics({
      overlappingNodeIds: [1, 2, 1],
      oobNodeIds: [2],
      unpoweredNodeIds: [1, 3],
      invalidWaterNodeIds: [3],
    });
    const map = buildNodeIssuesMap(diag);
    expect(map.get(1)).toEqual(['overlap', 'unpowered']);
    expect(map.get(2)).toEqual(['overlap', 'oob']);
    expect(map.get(3)).toEqual(['unpowered', 'water']);
    expect(map.has(99)).toBe(false);
    expect(buildNodeIssuesMap(undefined).size).toBe(0);
  });

  it('classifies severity and short tags for all node issue kinds', () => {
    expect(isSevereNodeIssue('overlap')).toBe(true);
    expect(isSevereNodeIssue('oob')).toBe(true);
    expect(isSevereNodeIssue('region')).toBe(true);
    expect(isSevereNodeIssue('unpowered')).toBe(false);
    expect(isSevereNodeIssue('bus')).toBe(false);
    expect(isSevereNodeIssue('water')).toBe(false);
    expect(isSevereNodeIssue('valleyIo')).toBe(false);
    expect(getIssueShortTag('unpowered')).toBe('PWR');
    expect(getIssueShortTag('overlap')).toBe('OVL');
  });

  it('summarizes node, unrouted net, and invalid conduit issues for the HUD', () => {
    const state = makeSessionState({
      diagnostics: makeEmptyDiagnostics({
        overlappingNodeIds: [1, 2],
        unpoweredNodeIds: [1],
        invalidConduitNetIndices: [1],
      }),
    });

    expect(getInvalidConduitNetSet(state.diagnostics).has(1)).toBe(true);
    const summaries = summarizeLayoutIssues(state);
    expect(summaries).toEqual([
      { kind: 'overlap', count: 2, nodeIds: [1, 2] },
      { kind: 'unpowered', count: 1, nodeIds: [1] },
      { kind: 'unrouted', count: 1, nodeIds: [1] },
      { kind: 'conduit', count: 1, nodeIds: [3] },
    ]);
  });
});
