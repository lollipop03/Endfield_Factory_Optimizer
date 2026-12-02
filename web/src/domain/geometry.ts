import type { FacilityNode, Port } from './types';

/** Effective width after applying 90-degree increments (mirrors FacilityNode::getW). */
export function getNodeWidth(node: Pick<FacilityNode, 'baseW' | 'baseH' | 'rotation'>): number {
  return node.rotation === 90 || node.rotation === 270 ? node.baseH : node.baseW;
}

/** Effective height after applying 90-degree increments (mirrors FacilityNode::getH). */
export function getNodeHeight(node: Pick<FacilityNode, 'baseW' | 'baseH' | 'rotation'>): number {
  return node.rotation === 90 || node.rotation === 270 ? node.baseW : node.baseH;
}

/** Transforms local facility ports into world grid coordinates (mirrors FacilityNode::getWorldPorts). */
export function getNodeWorldPorts(node: FacilityNode, locals: Port[]): Port[] {
  const { x, y, baseW, baseH, rotation } = node;
  return locals.map((p) => {
    let rx = p.x;
    let ry = p.y;
    let rdx = p.dx;
    let rdy = p.dy;
    if (rotation === 90) {
      rx = baseH - 1 - p.y;
      ry = p.x;
      rdx = -p.dy;
      rdy = p.dx;
    } else if (rotation === 180) {
      rx = baseW - 1 - p.x;
      ry = baseH - 1 - p.y;
      rdx = -p.dx;
      rdy = -p.dy;
    } else if (rotation === 270) {
      rx = p.y;
      ry = baseW - 1 - p.x;
      rdx = p.dy;
      rdy = -p.dx;
    }
    return { x: x + rx, y: y + ry, dx: rdx || 0, dy: rdy || 0, kind: p.kind };
  });
}
