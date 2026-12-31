<script lang="ts">
  // Copies a text and says whether it went, in words beside the button, to a screen reader as well.
  import { t, type Key } from './i18n.ts';

  let { text, label }: { text: string; label: Key } = $props();
  let said = $state('');
  let timer: ReturnType<typeof setTimeout> | undefined;
  $effect(() => () => clearTimeout(timer));

  async function copy(): Promise<void> {
    clearTimeout(timer);
    said = '';
    let ok = true;
    try {
      await navigator.clipboard.writeText(text);
    } catch {
      ok = false; // refused, or no clipboard at all
    }
    said = t(ok ? 'copied' : 'copy_failed');
    timer = setTimeout(() => (said = ''), 4000);
  }
</script>

<span class="copy">
  <button type="button" class="btn" onclick={() => void copy()}>{t(label)}</button>
  <span class="small" role="status">{said}</span>
</span>

<style>
  .copy {
    display: inline-flex;
    flex-wrap: wrap;
    align-items: center;
    gap: 0.5rem;
  }
</style>
