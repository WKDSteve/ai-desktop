// Builds the dashboard from ui/ into dashboard/, which is checked in: the server, its CMake build and the installer take
// that folder as it is and need no Node. CI builds it anew and refuses a difference (job `ui` of ci.yml).
import { svelte } from '@sveltejs/vite-plugin-svelte';
import { defineConfig } from 'vite';

export default defineConfig({
  plugins: [svelte()],
  base: './',
  build: {
    outDir: '../dashboard',
    emptyOutDir: true,
    target: 'baseline-widely-available',
    assetsInlineLimit: 0,
    modulePreload: false,
    cssCodeSplit: false,
    sourcemap: false,
    rolldownOptions: {
      output: {
        // Fixed names: the server answers a reload with 304 by the content, and a diff shows the file that changed.
        entryFileNames: 'app.js',
        assetFileNames: (asset) => (asset.names.some((name) => name.endsWith('.css')) ? 'style.css' : '[name][extname]'),
        codeSplitting: false,
      },
    },
  },
});
