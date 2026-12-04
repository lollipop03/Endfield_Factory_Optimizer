import { describe, expect, it } from 'vitest';
import facilitiesData from '../../data/facilities.json';
import {
  FACILITY_IMAGE_IDS,
  FacilityImageCache,
  getFacilityImageUrl,
} from '@/features/canvas/facilityImages';

describe('features/canvas/facilityImages', () => {
  it('registers a PNG icon for every facility in data/facilities.json', () => {
    const facilityIds = facilitiesData.map((f) => f.id).sort();
    const manifestIds = Array.from(FACILITY_IMAGE_IDS).sort();

    expect(manifestIds).toEqual(facilityIds);
  });

  it('resolves facility PNG URLs with case-insensitive IDs and normalized base paths', () => {
    expect(getFacilityImageUrl('ITEM_PORT_FURNANCE_1', './')).toBe(
      './images/facilities/ITEM_PORT_FURNANCE_1.png',
    );
    expect(getFacilityImageUrl('item_port_furnance_1', '/app')).toBe(
      '/app/images/facilities/ITEM_PORT_FURNANCE_1.png',
    );
    expect(getFacilityImageUrl('ITEM_LOG_SPLITTER', '/')).toBe(
      '/images/facilities/ITEM_LOG_SPLITTER.png',
    );
    expect(getFacilityImageUrl('UNKNOWN_CUSTOM_FACILITY', './')).toBeNull();
  });

  it('handles non-DOM environments safely in FacilityImageCache', () => {
    const cache = new FacilityImageCache('./');
    const unsub = cache.subscribe(() => {});
    expect(cache.getLoadedImage('ITEM_PORT_FURNANCE_1')).toBeNull();
    expect(cache.getLoadedImage('UNKNOWN_FACILITY')).toBeNull();
    unsub();
    cache.dispose();
  });
});
