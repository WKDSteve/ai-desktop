import { vitePreprocess } from '@sveltejs/vite-plugin-svelte';

export default {
  preprocess: vitePreprocess(),
  compilerOptions: {
    // From the rules alone, not from the path of the file: the output is the same on every machine (tools/check-ui-build).
    cssHash: ({ hash, css }) => `s-${hash(css)}`,
  },
};
