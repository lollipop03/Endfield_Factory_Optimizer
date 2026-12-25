/**
 * Shared validation and aggregation helpers for WASM and native CLI optimization benchmarks.
 */

import fs from 'node:fs';
import path from 'node:path';

const MANUAL_ITEM_IDS = new Set(['manual_link', 'manual_pipe_link', 'underground_conduit']);

/**
 * Computes the median of a non-empty numeric array.
 */
export function computeMedian(values) {
  if (!Array.isArray(values) || values.length === 0) return NaN;
  const sorted = [...values].sort((a, b) => a - b);
  const mid = Math.floor(sorted.length / 2);
  if (sorted.length % 2 === 1) return sorted[mid];
  return Math.round((sorted[mid - 1] + sorted[mid]) / 2);
}

/**
 * Computes a nearest-rank percentile (e.g. p=50 or p=95) of a numeric array.
 */
export function computePercentile(values, p) {
  if (!Array.isArray(values) || values.length === 0) return NaN;
  const sorted = [...values].sort((a, b) => a - b);
  const idx = Math.min(sorted.length - 1, Math.max(0, Math.ceil((p / 100) * sorted.length) - 1));
  return sorted[idx];
}

/**
 * Derives an independent per-trial seed from a base seed (-1 keeps runs random).
 */
export function deriveTrialSeed(baseSeed, trialIdx) {
  return baseSeed >= 0 ? baseSeed + trialIdx : -1;
}

/**
 * Computes tight footprint bounding-box area across all facility nodes.
 */
export function computeTightBBoxArea(nodes) {
  if (!Array.isArray(nodes) || nodes.length === 0) return 0;
  let minX = Infinity;
  let minY = Infinity;
  let maxX = -Infinity;
  let maxY = -Infinity;
  for (const n of nodes) {
    const w = n.rotation === 90 || n.rotation === 270 ? n.baseH : n.baseW;
    const h = n.rotation === 90 || n.rotation === 270 ? n.baseW : n.baseH;
    minX = Math.min(minX, n.x);
    minY = Math.min(minY, n.y);
    maxX = Math.max(maxX, n.x + w);
    maxY = Math.max(maxY, n.y + h);
  }
  return Math.max(0, maxX - minX) * Math.max(0, maxY - minY);
}

export function computeTotalRoutedLength(routes) {
  return (routes ?? []).reduce((sum, r) => sum + (r.success ? (r.length ?? 0) : 0), 0);
}

export function computeTotalBends(routes) {
  return (routes ?? []).reduce((sum, r) => sum + (r.success ? (r.bends ?? 0) : 0), 0);
}

/**
 * Verifies that every Valley IV Depot Loader/Unloader sits along an enabled
 * North or West IO line with its long edge aligned to that boundary.
 */
export function checkValleyIOLongSide(result) {
  const isWolong = result.ioLines?.region === 'wolong';
  const northLen = result.ioLines?.lengths?.[1] ?? 0;
  const westLen = result.ioLines?.lengths?.[3] ?? 0;
  if (isWolong || (northLen <= 0 && westLen <= 0)) return true;

  for (const n of result.nodes ?? []) {
    if (n.typeId !== 'ITEM_PORT_LOADER_1' && n.typeId !== 'ITEM_PORT_UNLOADER_1') continue;
    const w = n.rotation === 90 || n.rotation === 270 ? n.baseH : n.baseW;
    const h = n.rotation === 90 || n.rotation === 270 ? n.baseW : n.baseH;
    const onNorth = northLen > 0 && n.y === 0 && w >= h && n.x >= 0 && n.x + w <= northLen;
    const onWest = westLen > 0 && n.x === 0 && h >= w && n.y >= 0 && n.y + h <= westLen;
    if (!onNorth && !onWest) return false;
  }
  return true;
}

/**
 * Verifies that every node marked `pinned: true` in the input layout kept its
 * exact (x, y, rotation) coordinates in the optimized output.
 */
export function checkPinnedPreserved(inputNodes, outputNodes) {
  const pinnedInputs = (inputNodes ?? []).filter((n) => Boolean(n.pinned));
  if (pinnedInputs.length === 0) return { ok: true, detail: 'OK' };

  const outById = new Map();
  for (const n of outputNodes ?? []) {
    outById.set(n.id, n);
  }

  for (const src of pinnedInputs) {
    const dst = outById.get(src.id);
    if (!dst) {
      return { ok: false, detail: `pinned node ${src.id} missing from output` };
    }
    if (dst.x !== src.x || dst.y !== src.y || dst.rotation !== src.rotation) {
      return {
        ok: false,
        detail: `pinned node ${src.id} moved (${src.x},${src.y},rot=${src.rotation}) -> (${dst.x},${dst.y},rot=${dst.rotation})`,
      };
    }
  }
  return { ok: true, detail: 'OK' };
}

/**
 * Loads immutable game tables from `data/` to validate recipe-based benchmark cases.
 */
export function loadGameCatalog(repoRoot) {
  const dataDir = path.join(repoRoot, 'data');
  const facilities = JSON.parse(fs.readFileSync(path.join(dataDir, 'facilities.json'), 'utf8'));
  const recipes = JSON.parse(fs.readFileSync(path.join(dataDir, 'recipes.json'), 'utf8'));
  const items = JSON.parse(fs.readFileSync(path.join(dataDir, 'items.json'), 'utf8'));

  return {
    facilitiesById: new Map(facilities.map((f) => [f.id, f])),
    recipesById: new Map(recipes.map((r) => [r.id, r])),
    itemsById: new Map(items.map((it) => [it.id, it])),
  };
}

/**
 * Validates that a benchmark layout's facility types, dimensions, recipes,
 * item IDs, and transport kinds are consistent with `data/*.json`.
 */
export function validateCaseRecipeIntegrity(tc, catalog) {
  const errors = [];
  const nodes = tc?.layout?.nodes ?? [];
  const nets = tc?.layout?.nets ?? [];
  const isWolong = tc?.layout?.ioLines?.region === 'wolong';
  const nodeById = new Map();

  for (const n of nodes) {
    if (nodeById.has(n.id)) {
      errors.push(`duplicate node id ${n.id}`);
      continue;
    }
    nodeById.set(n.id, n);

    const fac = catalog.facilitiesById.get(n.typeId);
    if (!fac) {
      errors.push(`node ${n.id}: unknown typeId "${n.typeId}"`);
      continue;
    }
    if (n.baseW !== fac.gridW || n.baseH !== fac.gridH) {
      errors.push(`node ${n.id} (${n.typeId}): base ${n.baseW}x${n.baseH} != catalog ${fac.gridW}x${fac.gridH}`);
    }
    if (!isWolong && fac.wolongOnly) {
      errors.push(`node ${n.id} (${n.typeId}): wolongOnly facility in Valley IV case`);
    }
    if (n.recipeId) {
      const recipe = catalog.recipesById.get(n.recipeId);
      if (!recipe) {
        errors.push(`node ${n.id}: unknown recipeId "${n.recipeId}"`);
      } else if (recipe.facilityId !== n.typeId) {
        errors.push(
          `node ${n.id}: recipe "${n.recipeId}" requires ${recipe.facilityId}, not ${n.typeId}`,
        );
      }
    }
  }

  for (let i = 0; i < nets.length; i++) {
    const net = nets[i];
    const src = nodeById.get(net.srcId);
    const dst = nodeById.get(net.dstId);
    if (!src || !dst) {
      errors.push(`net[${i}]: missing endpoint (${net.srcId} -> ${net.dstId})`);
      continue;
    }
    if (net.srcId === net.dstId) {
      errors.push(`net[${i}]: self-loop on node ${net.srcId}`);
      continue;
    }
    if (!net.itemId || MANUAL_ITEM_IDS.has(net.itemId)) continue;

    const item = catalog.itemsById.get(net.itemId);
    if (!item) {
      errors.push(`net[${i}]: unknown itemId "${net.itemId}"`);
      continue;
    }
    const isPiped = Boolean(item.isLiquid || item.isGas);
    const transport = net.transport ?? (isPiped ? 'pipe' : 'conveyor');
    if (transport !== 'conduit' && isPiped !== (transport === 'pipe')) {
      errors.push(`net[${i}]: item "${net.itemId}" piped=${isPiped} conflicts with transport="${transport}"`);
    }

    if (src.recipeId) {
      const srcRecipe = catalog.recipesById.get(src.recipeId);
      if (srcRecipe && !srcRecipe.outputs.some((o) => o.itemId === net.itemId)) {
        errors.push(
          `net[${i}]: item "${net.itemId}" not in outputs of node ${src.id} recipe "${src.recipeId}"`,
        );
      }
    }
    if (dst.recipeId) {
      const dstRecipe = catalog.recipesById.get(dst.recipeId);
      if (dstRecipe && !dstRecipe.inputs.some((inp) => inp.itemId === net.itemId)) {
        errors.push(
          `net[${i}]: item "${net.itemId}" not in inputs of node ${dst.id} recipe "${dst.recipeId}"`,
        );
      }
    }
  }

  return { ok: errors.length === 0, errors };
}

/**
 * Resolves the required number of valid trials (defaults to all trials).
 */
export function resolveMinValidTrials(configuredMin, totalTrials) {
  if (configuredMin === undefined || configuredMin === null) return totalTrials;
  return Math.max(1, Math.min(totalTrials, configuredMin));
}

/**
 * Resolves effective benchmark thresholds for a given execution mode (e.g. "ST", "MT-4").
 */
export function resolveModeThresholds(tc, modeLabel) {
  const bench = tc.benchmark ?? {};
  const maxArea = bench.maxAreaByMode?.[modeLabel] ?? bench.maxArea;
  const maxMedianArea = bench.maxMedianAreaByMode?.[modeLabel] ?? bench.maxMedianArea;
  const maxWidth = bench.maxWidthByMode?.[modeLabel] ?? bench.maxWidth;
  const maxHeight = bench.maxHeightByMode?.[modeLabel] ?? bench.maxHeight;
  const minValidTrials = bench.minValidTrialsByMode?.[modeLabel] ?? bench.minValidTrials;
  const maxMedianTimeMs = tc.maxMedianTimeMsByMode?.[modeLabel] ?? tc.maxMedianTimeMs;
  const timeLimitMs = tc.timeLimitMsByMode?.[modeLabel] ?? tc.timeLimitMs;
  return { maxArea, maxMedianArea, maxWidth, maxHeight, minValidTrials, maxMedianTimeMs, timeLimitMs };
}
