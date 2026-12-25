import { describe, expect, it } from 'vitest';
import type { LiveFrame } from '@/domain';
import { WorkerWasmBackend } from '@/engine/workerClient';

class FakeWorker {
  onmessage: ((event: MessageEvent<unknown>) => void) | null = null;
  onerror: ((event: ErrorEvent) => void) | null = null;
  posted: Array<{ id: number; type: string }> = [];

  postMessage(msg: unknown): void {
    this.posted.push(msg as { id: number; type: string });
  }

  terminate(): void {
    // no-op
  }

  emit(data: unknown): void {
    this.onmessage?.({ data } as MessageEvent<unknown>);
  }
}

describe('engine/workerClient command queue', () => {
  it('dispatches one command at a time and delivers liveFrame while in flight', async () => {
    const fake = new FakeWorker();
    const backend = new WorkerWasmBackend(() => fake as unknown as Worker);

    const frames: LiveFrame[] = [];
    backend.onLiveFrame((f) => frames.push(f));

    const p1 = backend.exportLayoutJson();
    const p2 = backend.setStepsPerBatch(25);
    await Promise.resolve();

    expect(fake.posted).toHaveLength(1);
    expect(fake.posted[0].type).toBe('exportLayoutJson');

    const frame = { grid: { width: 10, height: 10 }, poses: [], stats: {} } as unknown as LiveFrame;
    fake.emit({ type: 'liveFrame', frame });
    expect(frames).toHaveLength(1);
    expect(fake.posted).toHaveLength(1);

    fake.emit({ type: 'response', id: fake.posted[0].id, ok: true, result: '{}' });
    expect(await p1).toBe('{}');

    await Promise.resolve();
    expect(fake.posted).toHaveLength(2);
    expect(fake.posted[1].type).toBe('setStepsPerBatch');

    fake.emit({ type: 'response', id: fake.posted[1].id, ok: true, result: null });
    await p2;
    backend.dispose();
  });

  it('isolates failed commands so subsequent queued commands still execute', async () => {
    const fake = new FakeWorker();
    const backend = new WorkerWasmBackend(() => fake as unknown as Worker);

    const p1 = backend.exportLayoutJson();
    const p2 = backend.setStepsPerBatch(10);
    await Promise.resolve();

    fake.emit({
      type: 'response',
      id: fake.posted[0].id,
      ok: false,
      error: 'Cannot export layout while optimization is running',
    });
    await expect(p1).rejects.toThrow('Cannot export layout while optimization is running');

    await Promise.resolve();
    expect(fake.posted).toHaveLength(2);
    fake.emit({ type: 'response', id: fake.posted[1].id, ok: true, result: null });
    await expect(p2).resolves.toBeNull();
    backend.dispose();
  });
});
