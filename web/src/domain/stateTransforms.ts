import type { LiveFrame, SessionState } from './types';

export function applyLiveFrameToState(prev: SessionState, frame: LiveFrame): SessionState {
  const poseMap = new Map<number, [number, number, number]>();
  for (const [id, x, y, rotation] of frame.poses) {
    poseMap.set(id, [x, y, rotation]);
  }
  const nodes = prev.nodes.map((node) => {
    const pose = poseMap.get(node.id);
    if (!pose) return node;
    if (node.x === pose[0] && node.y === pose[1] && node.rotation === pose[2]) {
      return node;
    }
    return { ...node, x: pose[0], y: pose[1], rotation: pose[2] };
  });
  return {
    ...prev,
    grid: frame.grid,
    nodes,
    stats: frame.stats,
  };
}
