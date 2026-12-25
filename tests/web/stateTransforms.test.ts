import { describe, expect, it } from 'vitest';
import { applyLiveFrameToState, resolveThreadLimits } from '@/domain/stateTransforms';
import type { LiveFrame, OptimizerStats, SessionState } from '@/domain/types';

function makeStats(overrides: Partial<OptimizerStats> = {}): OptimizerStats {
  return {
    temperature: 25,
    iteration: 100,
    energy: 500,
    bestEnergy: 480,
    hasBest: true,
    hasBestValid: true,
    bestValidGridW: 20,
    bestValidGridH: 20,
    gridW: 24,
    gridH: 24,
    isValid: true,
    wireLen: 30,
    overlap: 0,
    oob: 0,
    unrouted: 0,
    bends: 4,
    powerPenalty: 0,
    ioLinePenalty: 0,
    isSingleThreadRunning: true,
    isParallelRunning: false,
    isOptimizing: true,
    canUndo: false,
    supportsParallel: false,
    ...overrides,
  };
}

function makeSessionState(): SessionState {
  return {
    grid: { width: 24, height: 24 },
    ioLines: {
      enabled: true,
      region: 'valley_iv',
      lengths: [0, 20, 0, 20, 0, 0, 0, 0, 0],
      waterSides: [false, false, false, false],
      maxBusPorts: 1,
      maxBusSections: 8,
    },
    nodes: [
      { id: 0, typeId: 'A', baseW: 3, baseH: 3, x: 1, y: 2, rotation: 0, recipeId: '' },
      { id: 1, typeId: 'B', baseW: 3, baseH: 3, x: 8, y: 9, rotation: 90, recipeId: '' },
      { id: 2, typeId: 'C', baseW: 2, baseH: 2, x: 15, y: 15, rotation: 0, recipeId: '' },
    ],
    nets: [],
    routedNets: [],
    options: {
      initialTemp: 50,
      coolingRate: 0.999,
      autoShrink: true,
      enableLP: true,
      enableDynamicPorts: true,
      autoManagePylons: false,
      maxIterations: 0,
    },
    stats: makeStats(),
  };
}

describe('domain/stateTransforms', () => {
  it('updates moved nodes, grid, and stats while preserving references for unchanged nodes', () => {
    const prev = makeSessionState();
    const nextStats = makeStats({ iteration: 250, energy: 410, gridW: 22, gridH: 21 });
    const frame: LiveFrame = {
      grid: { width: 22, height: 21 },
      poses: [
        [0, 1, 2, 0], // unchanged pose -> keep reference
        [1, 10, 11, 180], // updated pose -> new object
        [999, 5, 5, 0], // unknown ID -> ignored safely
      ],
      stats: nextStats,
    };

    const next = applyLiveFrameToState(prev, frame);

    expect(next).not.toBe(prev);
    expect(next.grid).toEqual({ width: 22, height: 21 });
    expect(next.stats).toBe(nextStats);
    expect(next.nodes[0]).toBe(prev.nodes[0]);
    expect(next.nodes[1]).not.toBe(prev.nodes[1]);
    expect(next.nodes[1]).toEqual({ ...prev.nodes[1], x: 10, y: 11, rotation: 180 });
    // Node omitted from frame.poses remains untouched with original reference
    expect(next.nodes[2]).toBe(prev.nodes[2]);
    // Input state is not mutated
    expect(prev.nodes[1].x).toBe(8);
    expect(prev.grid.width).toBe(24);
    // Omitted frame.routedNets and frame.nets preserve previous references
    expect(next.routedNets).toBe(prev.routedNets);
    expect(next.nets).toBe(prev.nets);
  });

  it('applies live nets, routed, and failed nets from LiveFrame when present', () => {
    const prev = makeSessionState();
    const liveNets = [
      {
        srcId: 0,
        dstId: 1,
        itemId: 'ITEM_IRON_ORE',
        srcPortIdx: -1,
        dstPortIdx: 0,
        transport: 'conveyor' as const,
      },
      {
        srcId: 1,
        dstId: 2,
        itemId: 'ITEM_LIQUID_WATER',
        srcPortIdx: 0,
        dstPortIdx: 0,
        transport: 'pipe' as const,
      },
    ];
    const liveRoutes = [
      {
        netIdx: 0,
        success: true,
        length: 3,
        bends: 0,
        intersections: 0,
        srcPortIdx: 0,
        dstPortIdx: 0,
        transport: 'conveyor' as const,
        path: [
          [1, 2],
          [2, 2],
          [3, 2],
        ] as [number, number][],
      },
      {
        netIdx: 1,
        success: false,
        length: 0,
        bends: 0,
        intersections: 0,
        srcPortIdx: 0,
        dstPortIdx: 0,
        transport: 'pipe' as const,
        path: [] as [number, number][],
      },
    ];
    const frame: LiveFrame = {
      grid: { width: 24, height: 24 },
      poses: [],
      nets: liveNets,
      routedNets: liveRoutes,
      stats: makeStats({ unrouted: 1, isParallelRunning: true, isSingleThreadRunning: false }),
    };

    const next = applyLiveFrameToState(prev, frame);
    expect(next.nets).toEqual(liveNets);
    expect(next.routedNets).toEqual(liveRoutes);
    expect(next.routedNets[1].success).toBe(false);
  });

  it('caps thread limits to hardwareConcurrency and catalog bounds', () => {
    const defaults = { minThreads: 1, maxThreads: 8, defaultThreads: 4 };

    expect(resolveThreadLimits(defaults, 1)).toEqual({
      minThreads: 1,
      maxThreads: 1,
      defaultThreads: 1,
    });
    expect(resolveThreadLimits(defaults, 2)).toEqual({
      minThreads: 1,
      maxThreads: 2,
      defaultThreads: 2,
    });
    expect(resolveThreadLimits(defaults, 4)).toEqual({
      minThreads: 1,
      maxThreads: 4,
      defaultThreads: 4,
    });
    expect(resolveThreadLimits(defaults, 8)).toEqual({
      minThreads: 1,
      maxThreads: 8,
      defaultThreads: 4,
    });
    expect(resolveThreadLimits(defaults, 16)).toEqual({
      minThreads: 1,
      maxThreads: 8,
      defaultThreads: 4,
    });
    expect(resolveThreadLimits(defaults, undefined)).toEqual({
      minThreads: 1,
      maxThreads: 4,
      defaultThreads: 4,
    });
    expect(resolveThreadLimits(defaults, Number.NaN)).toEqual({
      minThreads: 1,
      maxThreads: 4,
      defaultThreads: 4,
    });
    expect(resolveThreadLimits(defaults, 0)).toEqual({
      minThreads: 1,
      maxThreads: 4,
      defaultThreads: 4,
    });
    expect(resolveThreadLimits(defaults, -2)).toEqual({
      minThreads: 1,
      maxThreads: 4,
      defaultThreads: 4,
    });
  });
});
