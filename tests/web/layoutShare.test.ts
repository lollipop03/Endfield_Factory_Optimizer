import { describe, expect, it } from 'vitest';
import {
  compactLayoutJsonForShare,
  decodeLayoutFromShareHash,
  encodeLayoutToShareHash,
  SHARE_HASH_PREFIX,
} from '@/domain';

const SAMPLE_EXPORTED_JSON = JSON.stringify({
  nodes: [
    { id: 0, typeId: 'ITEM_PORT_UNLOADER_1', baseW: 3, baseH: 1, x: 1, y: 0, rotation: 0, recipeId: '', connectedNodeIds: [1] },
    { id: 1, typeId: 'ITEM_PORT_FURNANCE_1', baseW: 3, baseH: 3, x: 1, y: 4, rotation: 0, recipeId: '', connectedNodeIds: [0] },
  ],
  nets: [
    { srcId: 0, dstId: 1, itemId: 'manual_link', srcPortIdx: 0, dstPortIdx: 0, transport: 'conveyor' },
  ],
  ioLines: { enabled: true, region: 'valley_iv', lengths: [0, 20, 0, 20, 0, 0, 0, 0, 0] },
  optimizerState: {
    hasState: true,
    currentState: { gridWidth: 24, gridHeight: 18, energy: 420, isValid: true },
    currentRouting: [{ netIdx: 0, success: true, path: [{ x: 2, y: 0 }, { x: 2, y: 4 }] }],
    bestValidNodes: [{ id: 0 }],
    bestValidRouting: [{ netIdx: 0 }],
  },
});

describe('domain/layoutShare', () => {
  it('strips volatile routing and best-valid metadata while preserving grid dimensions', () => {
    const compact = JSON.parse(compactLayoutJsonForShare(SAMPLE_EXPORTED_JSON));
    expect(compact.nodes).toHaveLength(2);
    expect(compact.nets).toHaveLength(1);
    expect(compact.ioLines.region).toBe('valley_iv');
    expect(compact.optimizerState).toEqual({
      hasState: true,
      currentState: { gridWidth: 24, gridHeight: 18 },
    });
  });

  it('round-trips a layout through compressed base64url hash encoding', async () => {
    const hash = await encodeLayoutToShareHash(SAMPLE_EXPORTED_JSON);
    expect(hash.startsWith(`${SHARE_HASH_PREFIX}z.`)).toBe(true);
    const payload = hash.slice(SHARE_HASH_PREFIX.length + 2);
    expect(payload).toMatch(/^[A-Za-z0-9\-_]+$/);
    expect(hash.length).toBeLessThan(SAMPLE_EXPORTED_JSON.length);

    const decoded = await decodeLayoutFromShareHash(hash);
    expect(decoded).not.toBeNull();
    const parsed = JSON.parse(decoded!);
    expect(parsed.nodes).toHaveLength(2);
    expect(parsed.nets).toHaveLength(1);
    expect(parsed.optimizerState.currentState).toEqual({ gridWidth: 24, gridHeight: 18 });
  });

  it('decodes uncompressed (#layout=u.) fallback payloads', async () => {
    const compact = compactLayoutJsonForShare(SAMPLE_EXPORTED_JSON);
    const b64url = btoa(compact).replace(/\+/g, '-').replace(/\//g, '_').replace(/=+$/g, '');
    const decoded = await decodeLayoutFromShareHash(`${SHARE_HASH_PREFIX}u.${b64url}`);
    expect(decoded).toBe(compact);
  });

  it('preserves pinned facility flags across compaction and share hash round-trip', async () => {
    const pinnedLayoutJson = JSON.stringify({
      nodes: [
        {
          id: 0,
          typeId: 'ITEM_PORT_UNLOADER_1',
          baseW: 3,
          baseH: 1,
          x: 1,
          y: 0,
          rotation: 0,
          recipeId: '',
          pinned: true,
        },
        {
          id: 1,
          typeId: 'ITEM_PORT_FURNANCE_1',
          baseW: 3,
          baseH: 3,
          x: 1,
          y: 4,
          rotation: 0,
          recipeId: '',
          pinned: false,
        },
      ],
      nets: [
        { srcId: 0, dstId: 1, itemId: 'manual_link', srcPortIdx: 0, dstPortIdx: 0, transport: 'conveyor' },
      ],
      ioLines: { enabled: true, region: 'valley_iv', lengths: [0, 20, 0, 20, 0, 0, 0, 0, 0] },
      optimizerState: {
        hasState: true,
        currentState: { gridWidth: 24, gridHeight: 18, energy: 420, isValid: true },
      },
    });

    const compact = JSON.parse(compactLayoutJsonForShare(pinnedLayoutJson));
    expect(compact.nodes[0].pinned).toBe(true);
    expect(compact.nodes[1].pinned).toBe(false);

    const hash = await encodeLayoutToShareHash(pinnedLayoutJson);
    const decoded = await decodeLayoutFromShareHash(hash);
    expect(decoded).not.toBeNull();
    const parsed = JSON.parse(decoded!);
    expect(parsed.nodes[0].pinned).toBe(true);
    expect(parsed.nodes[1].pinned).toBe(false);
  });

  it('returns null for absent, malformed, or corrupted hashes', async () => {
    expect(await decodeLayoutFromShareHash('')).toBeNull();
    expect(await decodeLayoutFromShareHash('#other=abc')).toBeNull();
    expect(await decodeLayoutFromShareHash('#layout=')).toBeNull();
    expect(await decodeLayoutFromShareHash('#layout=x.abcd')).toBeNull();
    expect(await decodeLayoutFromShareHash('#layout=z.!!!invalid!!!')).toBeNull();
    expect(await decodeLayoutFromShareHash('#layout=u.e30')).toBeNull(); // "{}" missing nodes/nets
  });
});
