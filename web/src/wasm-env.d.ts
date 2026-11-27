declare module '*/wasm/generated/endfield_wasm.js' {
  import type { EndfieldWasmModule } from './types/wasm';
  export default function createEndfieldModule(
    moduleOverrides?: Record<string, unknown>,
  ): Promise<EndfieldWasmModule>;
}
