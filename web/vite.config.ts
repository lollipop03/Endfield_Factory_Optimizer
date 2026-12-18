import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import type { Plugin } from 'vite';
import { defineConfig } from 'vitest/config';
import react from '@vitejs/plugin-react';

const disableCOI = process.env.VITE_DISABLE_COI === '1';
const coiHeaders = disableCOI
  ? undefined
  : {
      'Cross-Origin-Opener-Policy': 'same-origin',
      'Cross-Origin-Embedder-Policy': 'require-corp',
      'Cross-Origin-Resource-Policy': 'same-origin',
    };

const WASM_GENERATED_DIR = fileURLToPath(new URL('./generated/wasm', import.meta.url));
const ALLOWED_WASM_FILES = new Set([
  'endfield_wasm.js',
  'endfield_wasm.wasm',
  'endfield_wasm_threads.js',
  'endfield_wasm_threads.wasm',
]);
const REQUIRED_WASM_FILES = ['endfield_wasm.js', 'endfield_wasm.wasm'];

function wasmStaticAssetsPlugin(): Plugin {
  return {
    name: 'endfield-wasm-static-assets',
    configureServer(server) {
      server.middlewares.use((req, res, next) => {
        const pathname = (req.url ?? '').split('?')[0];
        const match = pathname.match(/\/wasm\/([^/]+)$/);
        if (!match) {
          next();
          return;
        }
        const filename = match[1];
        if (!ALLOWED_WASM_FILES.has(filename)) {
          next();
          return;
        }
        const filePath = path.join(WASM_GENERATED_DIR, filename);
        if (!fs.existsSync(filePath)) {
          res.statusCode = 404;
          res.end(`Missing WASM asset: ${filename}`);
          return;
        }
        res.setHeader(
          'Content-Type',
          filename.endsWith('.wasm') ? 'application/wasm' : 'application/javascript; charset=utf-8',
        );
        res.setHeader('Cache-Control', 'no-cache');
        if (coiHeaders) {
          for (const [k, v] of Object.entries(coiHeaders)) {
            res.setHeader(k, v);
          }
        }
        fs.createReadStream(filePath).pipe(res);
      });
    },
    writeBundle(options) {
      for (const reqFile of REQUIRED_WASM_FILES) {
        const src = path.join(WASM_GENERATED_DIR, reqFile);
        if (!fs.existsSync(src)) {
          throw new Error(`Missing required WASM build artifact: ${src}`);
        }
      }
      const outDir = path.resolve(
        options.dir ?? fileURLToPath(new URL('./dist', import.meta.url)),
        'wasm',
      );
      fs.mkdirSync(outDir, { recursive: true });
      for (const filename of ALLOWED_WASM_FILES) {
        const src = path.join(WASM_GENERATED_DIR, filename);
        if (fs.existsSync(src)) {
          fs.copyFileSync(src, path.join(outDir, filename));
        }
      }
    },
  };
}

export default defineConfig({
  base: './',
  plugins: [react(), wasmStaticAssetsPlugin()],
  resolve: {
    alias: {
      '@': fileURLToPath(new URL('./src', import.meta.url)),
    },
  },
  worker: {
    format: 'es',
  },
  server: {
    headers: coiHeaders,
  },
  preview: {
    headers: coiHeaders,
  },
  test: {
    dir: '../tests/web',
    include: ['**/*.test.ts'],
  },
});
