import { useCallback, useEffect, useRef, useState } from 'react';
import { createOptimizerBackend } from './api/optimizerClient';
import { FactoryCanvas } from './components/FactoryCanvas';
import type {
  Catalog,
  LiveFrame,
  OptimizerBackend,
  SessionState,
} from './types/optimizer';

export default function App() {
  const backendRef = useRef<OptimizerBackend | null>(null);
  const liveListenersRef = useRef(new Set<(frame: LiveFrame) => void>());

  const [catalog, setCatalog] = useState<Catalog | null>(null);
  const [session, setSession] = useState<SessionState | null>(null);
  const [selectedNodeId, setSelectedNodeId] = useState<number | null>(null);
  const [draggingFacilityType, setDraggingFacilityType] = useState<string | null>(null);
  const [error, setError] = useState<string | null>(null);

  useEffect(() => {
    const backend = createOptimizerBackend();
    backendRef.current = backend;

    const unsubLive = backend.onLiveFrame((frame) => {
      for (const listener of liveListenersRef.current) {
        listener(frame);
      }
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

  const subscribeLiveFrame = useCallback((listener: (frame: LiveFrame) => void) => {
    liveListenersRef.current.add(listener);
    return () => {
      liveListenersRef.current.delete(listener);
    };
  }, []);

  const handleAddFacility = useCallback((typeId: string, gx: number, gy: number) => {
    backendRef.current?.addFacility(typeId, gx, gy).then(({ id, state }) => {
      setSession(state);
      setSelectedNodeId(id);
    });
  }, []);

  const handleMoveFacility = useCallback((nodeId: number, gx: number, gy: number) => {
    backendRef.current?.moveFacility(nodeId, gx, gy).then(setSession);
  }, []);

  const handleRotateFacility = useCallback((nodeId: number) => {
    backendRef.current?.rotateFacility(nodeId).then(setSession);
  }, []);

  const handleRemoveFacility = useCallback((nodeId: number) => {
    backendRef.current?.removeFacility(nodeId).then(setSession);
  }, []);

  const handleAddConnection = useCallback(
    (srcNodeId: number, srcPortIdx: number, dstNodeId: number, dstPortIdx: number) => {
      backendRef.current
        ?.addConnection(srcNodeId, srcPortIdx, dstNodeId, dstPortIdx)
        .then(setSession);
    },
    [],
  );

  const handleRemoveConnectionsOnPort = useCallback(
    (nodeId: number, portIdx: number, isOutput: boolean) => {
      backendRef.current?.removeConnectionsOnPort(nodeId, portIdx, isOutput).then(setSession);
    },
    [],
  );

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
      <FactoryCanvas
        catalog={catalog}
        session={session}
        subscribeLiveFrame={subscribeLiveFrame}
        draggingFacilityType={draggingFacilityType}
        selectedNodeId={selectedNodeId}
        onSelectNode={setSelectedNodeId}
        onAddFacility={handleAddFacility}
        onMoveFacility={handleMoveFacility}
        onRotateFacility={handleRotateFacility}
        onRemoveFacility={handleRemoveFacility}
        onAddConnection={handleAddConnection}
        onRemoveConnectionsOnPort={handleRemoveConnectionsOnPort}
        onClearPaletteDrag={() => setDraggingFacilityType(null)}
      />
    </div>
  );
}
