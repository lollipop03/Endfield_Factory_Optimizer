/**
 * Facility PNG artwork manifest, URL resolver, and lazy HTML5 Canvas image cache.
 *
 * Official isometric PNG icons for all 50 facilities live under
 * web/public/images/facilities/<UPPERCASE_ID>.png (synced via
 * scripts/sync_game_data.py --sync-images from enkad.enka.network and
 * JamboChen/endfield-calc).
 */

export const FACILITY_IMAGE_IDS: ReadonlySet<string> = new Set([
  'ITEM_PORT_FURNANCE_1',
  'ITEM_PORT_GRINDER_1',
  'ITEM_PORT_SHAPER_1',
  'ITEM_PORT_WINDER_1',
  'ITEM_PORT_CMPT_MC_1',
  'ITEM_PORT_SEEDCOL_1',
  'ITEM_PORT_PLANTER_1',
  'ITEM_PORT_FILLING_PD_MC_1',
  'ITEM_PORT_TOOLS_ASM_MC_1',
  'ITEM_PORT_DISMANTLER_1',
  'ITEM_PORT_LIQUID_CLEANER_1',
  'ITEM_PORT_MIX_POOL_1',
  'ITEM_PORT_THICKENER_1',
  'ITEM_PORT_XIRANITE_OVEN_1',
  'ITEM_PORT_LIQUID_PURIFIER_1',
  'ITEM_PORT_MIX_POOL_2',
  'ITEM_PORT_PHASE_TRANS_1',
  'ITEM_PORT_PHASE_TRANS_2',
  'ITEM_PORT_GAS_REACTOR_1',
  'ITEM_PORT_VAPORIZER_1',
  'ITEM_PORT_MAGIC_BALANCER_1',
  'ITEM_PORT_PUMP_1',
  'ITEM_PORT_PUMP_2',
  'ITEM_PORT_GAS_PUMP_1',
  'ITEM_PORT_LIQUID_STORAGER_1',
  'ITEM_PORT_GAS_STORAGER_1',
  'ITEM_PORT_UDPIPE_LOADER_1',
  'ITEM_PORT_UDPIPE_LOADER_2',
  'ITEM_PORT_UDPIPE_UNLOADER_1',
  'ITEM_PORT_UDPIPE_UNLOADER_2',
  'ITEM_PORT_DUMPER_1',
  'ITEM_PORT_SQUIRTER_1',
  'ITEM_PORT_LOADER_1',
  'ITEM_PORT_UNLOADER_1',
  'ITEM_PORT_STORAGER_1',
  'ITEM_PORT_SP_HUB_1',
  'ITEM_PORT_SP_SUB_HUB_1',
  'ITEM_PORT_POWER_DIFFUSER_1',
  'ITEM_PORT_POWER_DIFFUSER_2',
  'ITEM_PORT_POWER_STA_1',
  'ITEM_PORT_LOG_HONGS_BUS_SOURCE',
  'ITEM_PORT_LOG_HONGS_BUS',
  'ITEM_LOG_CONNECTOR',
  'ITEM_LOG_CONVERGER',
  'ITEM_LOG_SPLITTER',
  'ITEM_LOG_CONDITIONER',
  'ITEM_LOG_PIPE_CONNECTOR',
  'ITEM_LOG_PIPE_CONVERGER',
  'ITEM_LOG_PIPE_SPLITTER',
  'ITEM_LOG_PIPE_CONDITIONER',
]);

/** Resolves the static PNG URL for a facility's artwork, or null if not registered. */
export function getFacilityImageUrl(typeId: string, baseUrl?: string): string | null {
  const upperId = typeId.toUpperCase();
  if (!FACILITY_IMAGE_IDS.has(upperId)) return null;
  const viteBase = (import.meta as { env?: { BASE_URL?: string } }).env?.BASE_URL;
  const rawBase = baseUrl ?? viteBase ?? './';
  const normalizedBase = rawBase.endsWith('/') ? rawBase : `${rawBase}/`;
  return `${normalizedBase}images/facilities/${upperId}.png`;
}

interface CacheEntry {
  status: 'loading' | 'loaded' | 'error';
  image: HTMLImageElement;
}

/**
 * Lazy browser-side image cache for HTML5 Canvas rendering.
 * Triggers subscribed listeners as PNG images finish decoding without forcing React re-renders.
 */
export class FacilityImageCache {
  private readonly entries = new Map<string, CacheEntry>();
  private readonly listeners = new Set<() => void>();
  private readonly baseUrl?: string;

  constructor(baseUrl?: string) {
    this.baseUrl = baseUrl;
  }

  subscribe(listener: () => void): () => void {
    this.listeners.add(listener);
    return () => {
      this.listeners.delete(listener);
    };
  }

  getLoadedImage(typeId: string): HTMLImageElement | null {
    const upperId = typeId.toUpperCase();
    const existing = this.entries.get(upperId);
    if (existing) {
      return existing.status === 'loaded' ? existing.image : null;
    }

    if (typeof Image === 'undefined') return null;
    const url = getFacilityImageUrl(upperId, this.baseUrl);
    if (!url) return null;

    const img = new Image();
    img.decoding = 'async';
    const entry: CacheEntry = { status: 'loading', image: img };
    this.entries.set(upperId, entry);

    img.onload = () => {
      entry.status = 'loaded';
      for (const listener of this.listeners) {
        listener();
      }
    };
    img.onerror = () => {
      entry.status = 'error';
    };
    img.src = url;
    return null;
  }

  /** Preloads the specified facility icons and resolves once all finish loading or erroring. */
  preload(typeIds: Iterable<string>): Promise<void> {
    if (typeof Image === 'undefined') return Promise.resolve();
    const pending: Promise<void>[] = [];
    for (const rawId of typeIds) {
      const upperId = rawId.toUpperCase();
      if (!FACILITY_IMAGE_IDS.has(upperId)) continue;
      this.getLoadedImage(upperId);
      const entry = this.entries.get(upperId);
      if (!entry || entry.status !== 'loading') continue;
      pending.push(
        new Promise<void>((resolve) => {
          entry.image.addEventListener('load', () => resolve(), { once: true });
          entry.image.addEventListener('error', () => resolve(), { once: true });
        }),
      );
    }
    return Promise.all(pending).then(() => undefined);
  }

  dispose(): void {
    this.listeners.clear();
  }
}
