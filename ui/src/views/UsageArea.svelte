<script lang="ts">
  // The area of the usage (GET /usage: metadata, never the text of a prompt or an answer): its filters in the side bar.
  import { untrack } from 'svelte';
  import ClearSelect from 'appkit-ui/ClearSelect.svelte';
  import { shellOf } from 'appkit-ui/shell';
  import { t } from '../lib/i18n.ts';
  import { usage, type Range } from '../lib/usage.svelte.ts';
  import UsageView from './UsageView.svelte';

  let { events }: { events: boolean } = $props();
  const shell = shellOf();
  $effect(() =>
    shell?.show({
      id: 'usage',
      label: t(events ? 'events' : 'usage'),
      side: { label: t('usage'), sections: [{ id: 'filter', label: t('filter'), content: filter }] },
    }),
  );
  $effect(() => untrack(() => void usage.load())); // once; a filter asks by itself

  function setProvider(provider: string): void {
    usage.provider = provider;
    void usage.load();
  }
</script>

{#snippet filter()}
  <div class="filter">
    <span aria-hidden="true">{t('provider')}</span>
    <ClearSelect
      id="usage-provider"
      aria-label={t('provider')}
      value={usage.provider}
      clearLabel={t('clear_provider')}
      onclear={() => setProvider('')}
      onchange={(e) => setProvider(e.currentTarget.value)}
    >
      <option value="">{t('all_providers')}</option>
      {#each usage.providers as provider (provider)}<option value={provider} translate="no">{provider}</option>{/each}
    </ClearSelect>
    <label for="usage-range">{t('range')}</label>
    <select id="usage-range" value={usage.range} onchange={(e) => {
      usage.range = e.currentTarget.value as Range;
      void usage.load();
    }}>
      {#each ['24h', '7d', '30d', 'all'] as const as range (range)}<option value={range}>{t(`range_${range}`)}</option>{/each}
    </select>
    <button type="button" class="btn" id="usage-refresh" onclick={() => void usage.load()}>{t('refresh')}</button>
  </div>
{/snippet}

<UsageView {events} />

<style>
  .filter {
    display: grid;
    gap: 0.35rem;
    padding: 0.25rem 0.75rem 0.75rem;
  }
  .filter label {
    margin-block-start: 0.4rem;
  }
  .btn {
    margin-block-start: 0.5rem;
  }
  .filter :global(.clear-select),
  .filter :global(select) {
    inline-size: 100%;
  }
  /* 24 px at least: the x is a target of its own. */
  .filter :global(.clear) {
    min-inline-size: 24px;
    min-block-size: 24px;
  }
  .filter :global(.clear-select > select.clearable) {
    padding-inline-end: 3rem;
  }
</style>
