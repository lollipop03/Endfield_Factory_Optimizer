/**
 * Shared validation helpers for WASM and native CLI optimization benchmarks.
 */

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
