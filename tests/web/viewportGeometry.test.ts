import { describe, expect, it } from 'vitest';
import type { CatalogConstants, FacilityNode, FacilityType } from '@/domain';
import {
  CELL_SIZE,
  computeFitCamera,
  getConduitSocketCenter,
  getPortCenter,
  getPortGuiSizeCells,
  getPortHitRadiusCells,
  hitTestConduitSocket,
  hitTestPort,
  hitTestTopmost,
  isCompactLogisticsJunction,
  screenToGrid,
  screenToWorld,
} from '@/features/canvas/viewportGeometry';

const CONSTANTS: CatalogConstants = {
  pylonId: 'ITEM_PORT_POWER_DIFFUSER_1',
  xiranitePylonId: 'ITEM_PORT_POWER_DIFFUSER_2',
  pylonRange: 12,
  logBridgeId: 'ITEM_LOG_CONNECTOR',
  logConvergerId: 'ITEM_LOG_CONVERGER',
  logSplitterId: 'ITEM_LOG_SPLITTER',
  logConditionerId: 'ITEM_LOG_CONDITIONER',
  logPipeBridgeId: 'ITEM_LOG_PIPE_CONNECTOR',
  logPipeConvergerId: 'ITEM_LOG_PIPE_CONVERGER',
  logPipeSplitterId: 'ITEM_LOG_PIPE_SPLITTER',
  logPipeConditionerId: 'ITEM_LOG_PIPE_CONDITIONER',
  loaderId: 'ITEM_PORT_LOADER_1',
  unloaderId: 'ITEM_PORT_UNLOADER_1',
  depotBusPortId: 'ITEM_PORT_LOG_HONGS_BUS_SOURCE',
  depotBusSectionId: 'ITEM_PORT_LOG_HONGS_BUS',
  pump1Id: 'ITEM_PORT_PUMP_1',
  pump2Id: 'ITEM_PORT_PUMP_2',
  gasPump1Id: 'ITEM_PORT_GAS_PUMP_1',
  pipeLoader1Id: 'ITEM_PORT_UDPIPE_LOADER_1',
  pipeLoader2Id: 'ITEM_PORT_UDPIPE_LOADER_2',
  pipeUnloader1Id: 'ITEM_PORT_UDPIPE_UNLOADER_1',
  pipeUnloader2Id: 'ITEM_PORT_UDPIPE_UNLOADER_2',
  udPipeMaxDistance: 300,
};

function makeFacilityType(overrides: Partial<FacilityType> & Pick<FacilityType, 'id'>): FacilityType {
  return {
    displayName: overrides.id,
    powerConsumption: 10,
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
    ...overrides,
  };
}

describe('features/canvas/viewportGeometry', () => {
  it('maps screen coordinates to world and grid coordinates accurately', () => {
    const cam = { targetX: 240, targetY: 120, zoom: 2 };
    expect(screenToWorld(400, 300, 800, 600, cam)).toEqual({ x: 240, y: 120 });
    expect(screenToWorld(448, 348, 800, 600, cam)).toEqual({ x: 264, y: 144 });

    const gridPos = screenToGrid(448, 348, 800, 600, cam);
    expect(gridPos.gx).toBeCloseTo(264 / CELL_SIZE);
    expect(gridPos.gy).toBeCloseTo(144 / CELL_SIZE);
  });

  it('applies compact sizing and directional offset only to 1x1 logistics junctions', () => {
    const splitter: FacilityNode = {
      id: 1,
      typeId: CONSTANTS.logSplitterId,
      baseW: 1,
      baseH: 1,
      x: 5,
      y: 7,
      rotation: 0,
      recipeId: '',
    };
    const machine: FacilityNode = {
      id: 2,
      typeId: 'ITEM_PORT_FURNANCE_1',
      baseW: 3,
      baseH: 3,
      x: 10,
      y: 10,
      rotation: 0,
      recipeId: '',
    };

    expect(isCompactLogisticsJunction(splitter, CONSTANTS)).toBe(true);
    expect(getPortGuiSizeCells(splitter, CONSTANTS)).toBeCloseTo(1 / 3);
    expect(getPortHitRadiusCells(splitter, CONSTANTS)).toBe(0.24);
    const compactCenter = getPortCenter(
      splitter,
      { x: 5, y: 7, dx: 0, dy: 1, kind: 'conveyor' },
      CONSTANTS,
    );
    expect(compactCenter.cx).toBeCloseTo(5.5);
    expect(compactCenter.cy).toBeCloseTo(7.5 + 1 / 3);

    expect(isCompactLogisticsJunction(machine, CONSTANTS)).toBe(false);
    expect(getPortGuiSizeCells(machine, CONSTANTS)).toBe(1);
    expect(getPortHitRadiusCells(machine, CONSTANTS)).toBe(0.45);
    expect(
      getPortCenter(machine, { x: 11, y: 10, dx: 0, dy: -1, kind: 'conveyor' }, CONSTANTS),
    ).toEqual({ cx: 11.5, cy: 10.5 });
  });

  it('hit-tests ports with transport kind filtering and conduit sockets', () => {
    const facilityMap = new Map<string, FacilityType>([
      [
        'MIX_UNIT',
        makeFacilityType({
          id: 'MIX_UNIT',
          inputPorts: [
            { x: 0, y: 0, dx: 0, dy: -1, kind: 'conveyor' },
            { x: 2, y: 0, dx: 0, dy: -1, kind: 'pipe' },
          ],
          outputPorts: [{ x: 1, y: 2, dx: 0, dy: 1, kind: 'conveyor' }],
        }),
      ],
    ]);

    const mixNode: FacilityNode = {
      id: 10,
      typeId: 'MIX_UNIT',
      baseW: 3,
      baseH: 3,
      x: 4,
      y: 6,
      rotation: 0,
      recipeId: '',
    };

    expect(hitTestPort(mixNode, 6.5, 6.5, false, facilityMap, CONSTANTS, 'pipe')).toBe(1);
    expect(hitTestPort(mixNode, 6.5, 6.5, false, facilityMap, CONSTANTS, 'conveyor')).toBe(-1);
    expect(hitTestPort(mixNode, 5.5, 8.5, true, facilityMap, CONSTANTS)).toBe(0);

    const inlet: FacilityNode = {
      id: 20,
      typeId: CONSTANTS.pipeLoader1Id,
      baseW: 3,
      baseH: 3,
      x: 1,
      y: 2,
      rotation: 0,
      recipeId: '',
    };
    const center = getConduitSocketCenter(inlet);
    expect(center).toEqual({ cx: 2.5, cy: 3.5 });
    expect(hitTestConduitSocket(inlet, 2.5, 3.5, CONSTANTS, true)).toEqual({
      nodeId: 20,
      portIdx: -1,
      isOutput: true,
      kind: 'conduit',
    });
    expect(hitTestConduitSocket(inlet, 2.5, 3.5, CONSTANTS, false)).toBeNull();
  });

  it('prefers topmost nodes and ports over bodies in hitTestTopmost', () => {
    const facilityMap = new Map<string, FacilityType>([
      [
        'UNIT',
        makeFacilityType({
          id: 'UNIT',
          outputPorts: [{ x: 0, y: 0, dx: 0, dy: -1, kind: 'conveyor' }],
        }),
      ],
    ]);
    const bottom: FacilityNode = {
      id: 1,
      typeId: 'UNIT',
      baseW: 3,
      baseH: 3,
      x: 0,
      y: 0,
      rotation: 0,
      recipeId: '',
    };
    const top: FacilityNode = {
      id: 2,
      typeId: 'UNIT',
      baseW: 3,
      baseH: 3,
      x: 1,
      y: 1,
      rotation: 0,
      recipeId: '',
    };

    // (1.5, 1.5) is the output port of `top` (index 1 > index 0)
    expect(hitTestTopmost([bottom, top], 1.5, 1.5, facilityMap, CONSTANTS)).toEqual({
      port: { nodeId: 2, portIdx: 0, isOutput: true, kind: 'conveyor' },
      nodeId: 2,
    });
    // (2.5, 2.5) hits body of `top`
    expect(hitTestTopmost([bottom, top], 2.5, 2.5, facilityMap, CONSTANTS)).toEqual({
      port: null,
      nodeId: 2,
    });
    // Misses all nodes
    expect(hitTestTopmost([bottom, top], 20, 20, facilityMap, CONSTANTS)).toEqual({
      port: null,
      nodeId: null,
    });
  });

  it('computes a centered, zoom-clamped camera in computeFitCamera', () => {
    const fit = computeFitCamera(20, 10, 1200, 800);
    expect(fit.targetX).toBe((20 * CELL_SIZE) / 2);
    expect(fit.targetY).toBe((10 * CELL_SIZE) / 2);
    expect(fit.zoom).toBeGreaterThanOrEqual(0.25);
    expect(fit.zoom).toBeLessThanOrEqual(2.5);

    // Extreme dimensions clamp to [0.25, 2.5]
    expect(computeFitCamera(2, 2, 10000, 10000).zoom).toBe(2.5);
    expect(computeFitCamera(500, 500, 200, 200).zoom).toBe(0.25);
  });
});
