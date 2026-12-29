<script lang="ts">
  // The answer of a model: foreign text, in a box that scrolls. While it grows, its end stays in view, unless the person
  // scrolled up to read.
  let { id, label, text }: { id: string; label: string; text: string } = $props();
  let box: HTMLElement | undefined = $state();

  $effect.pre(() => {
    void text;
    if (!box) return;
    const node = box;
    if (node.scrollTop + node.clientHeight < node.scrollHeight - 24) return;
    requestAnimationFrame(() => (node.scrollTop = node.scrollHeight));
  });
</script>

<!-- svelte-ignore a11y_no_noninteractive_tabindex (it scrolls: the keyboard has to reach it) -->
<div {id} class="output" role="group" aria-label={label} tabindex="0" bind:this={box}>{text}</div>

<style>
  .output {
    max-block-size: 60dvh;
    overflow: auto;
    padding: 0.75rem 1rem;
    background: var(--surface);
    border: 1px solid var(--line);
    border-radius: var(--radius);
    font-family: var(--mono);
    line-height: 1.55;
    white-space: pre-wrap;
    overflow-wrap: anywhere;
  }
</style>
