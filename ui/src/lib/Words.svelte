<script lang="ts">
  // A text with names, identifiers or paths in its {holes}: a translation of the page leaves those alone, the text
  // around them stays translatable.
  import { t, type Key } from './i18n.ts';

  let { text, values }: { text: Key; values: Record<string, string | number> } = $props();
  const parts = $derived(t(text).split(/\{(\w+)\}/));
</script>

{#each parts as part, i (i)}{#if i % 2}<span translate="no">{values[part] ?? part}</span>{:else}{part}{/if}{/each}
