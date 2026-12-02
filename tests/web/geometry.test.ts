import { describe, expect, it } from 'vitest';
import { getNodeHeight, getNodeWidth, getNodeWorldPorts } from '@/domain/geometry';
import type { FacilityNode, Port } from '@/domain/types';

function makeNode(overrides: Partial<FacilityNode> = {}): FacilityNode {
  return {
    id: 1,
    typeId: 'ITEM_PORT_FILLING_PD_MC_1',
    baseW: 6,
    baseH: 4,
    x: 10,
    y: 20,
    rotation: 0,
    recipeId: '',
    ...overrides,
  };
}

describe('domain/geometry', () => {
  it('computes rotated node dimensions for 0/90/180/270 degrees', () => {
    const base = { baseW: 6, baseH: 4 };
    expect(getNodeWidth({ ...base, rotation: 0 })).toBe(6);
    expect(getNodeHeight({ ...base, rotation: 0 })).toBe(4);

    expect(getNodeWidth({ ...base, rotation: 90 })).toBe(4);
    expect(getNodeHeight({ ...base, rotation: 90 })).toBe(6);

    expect(getNodeWidth({ ...base, rotation: 180 })).toBe(6);
    expect(getNodeHeight({ ...base, rotation: 180 })).toBe(4);

    expect(getNodeWidth({ ...base, rotation: 270 })).toBe(4);
    expect(getNodeHeight({ ...base, rotation: 270 })).toBe(6);
  });

  it('transforms local port coordinates and directions across all 90-degree rotations', () => {
    const locals: Port[] = [
      { x: 1, y: 0, dx: 0, dy: -1, kind: 'conveyor' },
      { x: 5, y: 2, dx: 1, dy: 0, kind: 'pipe' },
    ];

    expect(getNodeWorldPorts(makeNode({ rotation: 0 }), locals)).toEqual([
      { x: 11, y: 20, dx: 0, dy: -1, kind: 'conveyor' },
      { x: 15, y: 22, dx: 1, dy: 0, kind: 'pipe' },
    ]);

    // 90 deg CW: rx = baseH - 1 - py, ry = px, rdx = -pdy, rdy = pdx
    expect(getNodeWorldPorts(makeNode({ rotation: 90 }), locals)).toEqual([
      { x: 13, y: 21, dx: 1, dy: 0, kind: 'conveyor' },
      { x: 11, y: 25, dx: 0, dy: 1, kind: 'pipe' },
    ]);

    // 180 deg: rx = baseW - 1 - px, ry = baseH - 1 - py, rdx = -pdx, rdy = -pdy
    expect(getNodeWorldPorts(makeNode({ rotation: 180 }), locals)).toEqual([
      { x: 14, y: 23, dx: 0, dy: 1, kind: 'conveyor' },
      { x: 10, y: 21, dx: -1, dy: 0, kind: 'pipe' },
    ]);

    // 270 deg CW: rx = py, ry = baseW - 1 - px, rdx = pdy, rdy = -pdx
    expect(getNodeWorldPorts(makeNode({ rotation: 270 }), locals)).toEqual([
      { x: 10, y: 24, dx: -1, dy: 0, kind: 'conveyor' },
      { x: 12, y: 20, dx: 0, dy: -1, kind: 'pipe' },
    ]);
  });

  it('keeps rotated port coordinates strictly within the rotated bounding box', () => {
    const port: Port = { x: 2, y: 0, dx: 0, dy: -1, kind: 'conveyor' };
    for (const rotation of [0, 90, 180, 270]) {
      const node = makeNode({ baseW: 3, baseH: 1, x: 4, y: 7, rotation });
      const [world] = getNodeWorldPorts(node, [port]);
      expect(world.x).toBeGreaterThanOrEqual(node.x);
      expect(world.x).toBeLessThan(node.x + getNodeWidth(node));
      expect(world.y).toBeGreaterThanOrEqual(node.y);
      expect(world.y).toBeLessThan(node.y + getNodeHeight(node));
    }
  });
});
