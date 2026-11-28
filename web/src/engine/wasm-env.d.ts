declare module '@wasm/endfield_wasm.js' {
  import type { EndfieldWasmModule } from './wasm.types';
  export default function createEndfieldModule(
    moduleOverrides?: Record<string, unknown>,
  ): Promise<EndfieldWasmModule>;
}
