<script lang="ts">
  import { backends } from './backends.svelte.ts';

  let {
    id,
    label,
    value = $bindable(),
    placeholder,
    name,
  }: { id: string; label: string; value: string; placeholder: string; name?: string } = $props();
</script>

<input
  {id}
  {name}
  bind:value
  {placeholder}
  aria-label={label}
  list="models"
  spellcheck="false"
  autocomplete="off"
  onfocus={() => void backends.fillPresets()}
/>

<style>
  input {
    flex: 1 1 14rem;
    min-inline-size: 0;
  }
</style>
