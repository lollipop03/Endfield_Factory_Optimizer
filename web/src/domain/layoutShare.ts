/**
 * Zero-dependency URL hash sharing for factory blueprints.
 *
 * Strips volatile routing/best-state metadata so URLs stay compact, then
 * compresses with native CompressionStream('deflate-raw') + base64url
 * (`#layout=z.<payload>`), falling back to uncompressed UTF-8 (`#layout=u.<payload>`).
 */

export const SHARE_HASH_PREFIX = '#layout=';

interface MinimalShareLayout {
  nodes: unknown[];
  nets: unknown[];
  ioLines?: unknown;
  optimizerState?: {
    hasState: true;
    currentState: { gridWidth: number; gridHeight: number };
  };
}

/** Strips heavy routing and best-valid snapshots while preserving grid dimensions. */
export function compactLayoutJsonForShare(jsonText: string): string {
  const parsed = JSON.parse(jsonText) as Record<string, unknown>;
  if (!parsed || typeof parsed !== 'object' || !Array.isArray(parsed.nodes) || !Array.isArray(parsed.nets)) {
    throw new Error('Invalid layout JSON structure');
  }

  const compact: MinimalShareLayout = {
    nodes: parsed.nodes,
    nets: parsed.nets,
  };
  if (parsed.ioLines && typeof parsed.ioLines === 'object') {
    compact.ioLines = parsed.ioLines;
  }

  const optState = parsed.optimizerState as
    | { currentState?: { gridWidth?: unknown; gridHeight?: unknown } }
    | undefined;
  const gridW = optState?.currentState?.gridWidth;
  const gridH = optState?.currentState?.gridHeight;
  if (typeof gridW === 'number' && gridW > 0 && typeof gridH === 'number' && gridH > 0) {
    compact.optimizerState = {
      hasState: true,
      currentState: { gridWidth: gridW, gridHeight: gridH },
    };
  }

  return JSON.stringify(compact);
}

function bytesToBase64Url(bytes: Uint8Array): string {
  let binary = '';
  for (let i = 0; i < bytes.length; i++) {
    binary += String.fromCharCode(bytes[i]);
  }
  return btoa(binary).replace(/\+/g, '-').replace(/\//g, '_').replace(/=+$/g, '');
}

function base64UrlToBytes(encoded: string): Uint8Array {
  if (!/^[A-Za-z0-9\-_]+$/.test(encoded)) {
    throw new Error('Invalid base64url characters');
  }
  const base64 = encoded.replace(/-/g, '+').replace(/_/g, '/');
  const padded = base64 + '='.repeat((4 - (base64.length % 4)) % 4);
  const binary = atob(padded);
  const bytes = new Uint8Array(binary.length);
  for (let i = 0; i < binary.length; i++) {
    bytes[i] = binary.charCodeAt(i);
  }
  return bytes;
}

async function readStreamBytes(stream: ReadableStream<Uint8Array>): Promise<Uint8Array> {
  const reader = stream.getReader();
  const chunks: Uint8Array[] = [];
  let total = 0;
  for (;;) {
    const { done, value } = await reader.read();
    if (done) break;
    chunks.push(value);
    total += value.length;
  }
  const merged = new Uint8Array(total);
  let offset = 0;
  for (const chunk of chunks) {
    merged.set(chunk, offset);
    offset += chunk.length;
  }
  return merged;
}

async function deflateBytes(input: Uint8Array): Promise<Uint8Array> {
  const cs = new CompressionStream('deflate-raw');
  const writer = cs.writable.getWriter();
  const writePromise = writer.write(input as Uint8Array<ArrayBuffer>).then(() => writer.close());
  const [compressed] = await Promise.all([readStreamBytes(cs.readable), writePromise]);
  return compressed;
}

async function inflateBytes(input: Uint8Array): Promise<Uint8Array> {
  const ds = new DecompressionStream('deflate-raw');
  const writer = ds.writable.getWriter();
  const writePromise = writer.write(input as Uint8Array<ArrayBuffer>).then(() => writer.close());
  const [decompressed] = await Promise.all([readStreamBytes(ds.readable), writePromise]);
  return decompressed;
}

/** Encodes a layout JSON string into a compact `#layout=...` URL hash. */
export async function encodeLayoutToShareHash(jsonText: string): Promise<string> {
  const compact = compactLayoutJsonForShare(jsonText);
  const rawBytes = new TextEncoder().encode(compact);

  if (typeof CompressionStream !== 'undefined') {
    try {
      const compressed = await deflateBytes(rawBytes);
      if (compressed.length < rawBytes.length) {
        return `${SHARE_HASH_PREFIX}z.${bytesToBase64Url(compressed)}`;
      }
    } catch {
      // Fall back to uncompressed base64url when deflate-raw is unsupported.
    }
  }
  return `${SHARE_HASH_PREFIX}u.${bytesToBase64Url(rawBytes)}`;
}

/** Decodes a `#layout=...` hash back into layout JSON, or null if absent/invalid. */
export async function decodeLayoutFromShareHash(hash: string): Promise<string | null> {
  if (!hash.startsWith(SHARE_HASH_PREFIX)) return null;
  const body = hash.slice(SHARE_HASH_PREFIX.length);
  if (body.length < 3) return null;

  const mode = body.slice(0, 2);
  const payload = body.slice(2);
  if (!payload) return null;

  try {
    const bytes = base64UrlToBytes(payload);
    let rawBytes: Uint8Array;
    if (mode === 'z.') {
      if (typeof DecompressionStream === 'undefined') return null;
      rawBytes = await inflateBytes(bytes);
    } else if (mode === 'u.') {
      rawBytes = bytes;
    } else {
      return null;
    }
    const decoded = new TextDecoder().decode(rawBytes);
    const parsed = JSON.parse(decoded) as Record<string, unknown>;
    if (!parsed || typeof parsed !== 'object' || !Array.isArray(parsed.nodes) || !Array.isArray(parsed.nets)) {
      return null;
    }
    return decoded;
  } catch {
    return null;
  }
}
