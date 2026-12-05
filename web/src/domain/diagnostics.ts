import type { LayoutDiagnostics, SessionState } from './types';

export type NodeIssueKind =
  | 'overlap'
  | 'oob'
  | 'region'
  | 'unpowered'
  | 'valleyIo'
  | 'bus'
  | 'water';

export type LayoutIssueKind = NodeIssueKind | 'unrouted' | 'conduit';

export interface IssueCategorySummary {
  kind: LayoutIssueKind;
  count: number;
  nodeIds: number[];
}

const SHORT_TAGS: Record<NodeIssueKind, string> = {
  overlap: 'OVL',
  oob: 'OOB',
  region: 'REG',
  unpowered: 'PWR',
  valleyIo: 'IO',
  bus: 'BUS',
  water: 'WTR',
};

/** Returns true for hard placement/region violations rendered in red (vs amber operational warnings). */
export function isSevereNodeIssue(kind: NodeIssueKind): boolean {
  return kind === 'overlap' || kind === 'oob' || kind === 'region';
}

export function getIssueShortTag(kind: NodeIssueKind): string {
  return SHORT_TAGS[kind];
}

/** Groups C++-computed node diagnostics by facility node ID in severity order. */
export function buildNodeIssuesMap(diagnostics?: LayoutDiagnostics): Map<number, NodeIssueKind[]> {
  const map = new Map<number, NodeIssueKind[]>();
  if (!diagnostics) return map;

  const pushAll = (ids: number[], kind: NodeIssueKind) => {
    for (const id of ids) {
      let list = map.get(id);
      if (!list) {
        list = [];
        map.set(id, list);
      }
      if (!list.includes(kind)) list.push(kind);
    }
  };

  pushAll(diagnostics.overlappingNodeIds, 'overlap');
  pushAll(diagnostics.oobNodeIds, 'oob');
  pushAll(diagnostics.illegalRegionNodeIds, 'region');
  pushAll(diagnostics.unpoweredNodeIds, 'unpowered');
  pushAll(diagnostics.invalidValleyIONodeIds, 'valleyIo');
  pushAll(diagnostics.invalidBusNodeIds, 'bus');
  pushAll(diagnostics.invalidWaterNodeIds, 'water');
  return map;
}

export function getInvalidConduitNetSet(diagnostics?: LayoutDiagnostics): Set<number> {
  return new Set(diagnostics?.invalidConduitNetIndices ?? []);
}

/** Summarizes all active layout issues (per-node diagnostics + unrouted/conduit net failures). */
export function summarizeLayoutIssues(state: SessionState): IssueCategorySummary[] {
  const summaries: IssueCategorySummary[] = [];
  const diag = state.diagnostics;

  const addNodeGroup = (kind: NodeIssueKind, ids?: number[]) => {
    if (!ids || ids.length === 0) return;
    summaries.push({ kind, count: ids.length, nodeIds: ids });
  };

  if (diag) {
    addNodeGroup('overlap', diag.overlappingNodeIds);
    addNodeGroup('oob', diag.oobNodeIds);
    addNodeGroup('region', diag.illegalRegionNodeIds);
    addNodeGroup('unpowered', diag.unpoweredNodeIds);
    addNodeGroup('valleyIo', diag.invalidValleyIONodeIds);
    addNodeGroup('bus', diag.invalidBusNodeIds);
    addNodeGroup('water', diag.invalidWaterNodeIds);
  }

  const unroutedNodeIds: number[] = [];
  let unroutedCount = 0;
  for (const r of state.routedNets) {
    if (r.success || r.transport === 'conduit') continue;
    unroutedCount++;
    const net = state.nets[r.netIdx];
    if (net && !unroutedNodeIds.includes(net.srcId)) unroutedNodeIds.push(net.srcId);
  }
  if (unroutedCount > 0) {
    summaries.push({ kind: 'unrouted', count: unroutedCount, nodeIds: unroutedNodeIds });
  }

  const invalidConduits = diag?.invalidConduitNetIndices ?? [];
  if (invalidConduits.length > 0) {
    const conduitNodeIds: number[] = [];
    for (const netIdx of invalidConduits) {
      const net = state.nets[netIdx];
      if (net && !conduitNodeIds.includes(net.srcId)) conduitNodeIds.push(net.srcId);
    }
    summaries.push({ kind: 'conduit', count: invalidConduits.length, nodeIds: conduitNodeIds });
  }

  return summaries;
}
