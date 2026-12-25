import type { LiveFrame, OptimizerDefaults, RoutedNet, SessionState } from './types';

export interface ThreadLimits {
  minThreads: number;
  maxThreads: number;
  defaultThreads: number;
}

export function resolveThreadLimits(
  defaults: Pick<OptimizerDefaults, 'minThreads' | 'maxThreads' | 'defaultThreads'>,
  hardwareConcurrency?: number,
): ThreadLimits {
  const minThreads = Math.max(1, Math.floor(defaults.minThreads));
  const maxBound = Math.max(minThreads, Math.floor(defaults.maxThreads));
  const hasValidHw =
    typeof hardwareConcurrency === 'number' &&
    Number.isFinite(hardwareConcurrency) &&
    hardwareConcurrency >= 1;
  const fallbackThreads = Math.min(
    maxBound,
    Math.max(minThreads, Math.floor(defaults.defaultThreads)),
  );
  const maxThreads = hasValidHw
    ? Math.max(minThreads, Math.min(maxBound, Math.floor(hardwareConcurrency)))
    : fallbackThreads;
  const defaultThreads = Math.max(
    minThreads,
    Math.min(maxThreads, Math.floor(defaults.defaultThreads)),
  );
  return { minThreads, maxThreads, defaultThreads };
}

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
  const nets = frame.nets ?? prev.nets;
  const routedNets: RoutedNet[] = frame.routedNets ?? prev.routedNets;
  return {
    ...prev,
    grid: frame.grid,
    nodes,
    nets,
    routedNets,
    stats: frame.stats,
  };
}
