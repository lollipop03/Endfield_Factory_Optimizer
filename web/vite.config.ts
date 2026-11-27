import { defineConfig } from 'vite';
import react from '@vitejs/plugin-react';

const enableCOI = process.env.VITE_ENABLE_COI === '1';

export default defineConfig({
  base: './',
  plugins: [react()],
  worker: {
    format: 'es',
  },
  optimizeDeps: {
    exclude: ['./src/wasm/generated/endfield_wasm.js'],
  },
  server: {
    headers: enableCOI
      ? {
          'Cross-Origin-Opener-Policy': 'same-origin',
          'Cross-Origin-Embedder-Policy': 'require-corp',
        }
      : undefined,
  },
});
