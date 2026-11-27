import { useEffect, useRef, useState } from 'react';
import { createOptimizerBackend } from './api/optimizerClient';
import {
  applyLiveFrameToState,
  type Catalog,
  type OptimizerBackend,
  type SessionState,
} from './types/optimizer';

export default function App() {
  const backendRef = useRef<OptimizerBackend | null>(null);
  const [catalog, setCatalog] = useState<Catalog | null>(null);
  const [session, setSession] = useState<SessionState | null>(null);
  const [error, setError] = useState<string | null>(null);

  useEffect(() => {
    const backend = createOptimizerBackend();
    backendRef.current = backend;

    const unsubLive = backend.onLiveFrame((frame) => {
      setSession((prev) => (prev ? applyLiveFrameToState(prev, frame) : prev));
    });
    const unsubState = backend.onStateChange((next) => {
      setSession(next);
    });

    backend
      .init()
      .then(({ catalog: loadedCatalog, state }) => {
        setCatalog(loadedCatalog);
        setSession(state);
      })
      .catch((err) => {
        setError(err instanceof Error ? err.message : String(err));
      });

    return () => {
      unsubLive();
      unsubState();
      backend.dispose();
      backendRef.current = null;
    };
  }, []);

  if (error) {
    return (
      <div className="app-loading">
        <h1>Failed to initialize WebAssembly optimizer</h1>
        <p className="text-error">{error}</p>
      </div>
    );
  }

  if (!catalog || !session) {
    return (
      <div className="app-loading">
        <p>Loading Endfield Factory Optimizer (WASM)...</p>
      </div>
    );
  }

  return (
    <div className="app-shell">
      <div className="app-loading">
        <h1>Endfield Factory Optimizer</h1>
        <p>
          WASM Ready &middot; {catalog.counts.facilities} facilities &middot;{' '}
          {session.grid.width}&times;{session.grid.height} grid
        </p>
      </div>
    </div>
  );
}
