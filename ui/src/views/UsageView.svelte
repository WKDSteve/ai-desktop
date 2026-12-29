<script lang="ts">
  // The usage by provider: one table with its total, or the last events. The filters stand in the side bar.
  import { formatCost, formatInt, formatMs, formatTs } from '../lib/format.ts';
  import { t } from '../lib/i18n.ts';
  import { usage, type Group } from '../lib/usage.svelte.ts';

  let { events }: { events: boolean } = $props();
  const totals = $derived(usage.data?.totals ?? {});
  const rows = $derived(Object.entries(usage.data?.by_provider ?? {}).sort(([a], [b]) => (a < b ? -1 : 1)));
</script>

{#snippet figures(group: Group)}
  <td class="num">{formatInt(group.requests)}</td>
  <td class="num">{formatInt(group.prompt_tokens)}</td>
  <td class="num">{formatInt(group.completion_tokens)}</td>
  <td class="num">{formatCost(group.cost_usd)}</td>
{/snippet}

<div class="view wide">
  {#if !events}
    <h1>{t('usage')}</h1>
    <!-- svelte-ignore a11y_no_noninteractive_tabindex (it scrolls sideways when it does not fit) -->
    <div class="scroll" role="group" aria-label={t('by_provider')} tabindex="0">
      <table id="usage-by-provider">
        <thead>
          <tr>
            <th scope="col">{t('provider')}</th>
            <th scope="col" class="num">{t('requests')}</th>
            <th scope="col" class="num">{t('prompt_tokens')}</th>
            <th scope="col" class="num">{t('completion_tokens')}</th>
            <th scope="col" class="num">{t('cost_usd')}</th>
          </tr>
        </thead>
        <tbody>
          {#each rows as [provider, group] (provider)}
            <tr><th scope="row" class="foreign" translate="no">{provider}</th>{@render figures(group)}</tr>
          {:else}
            <tr><td colspan="5" class="muted">{usage.data ? t('no_events') : t('loading')}</td></tr>
          {/each}
        </tbody>
        {#if rows.length}
          <tfoot>
            <tr id="usage-total"><th scope="row">{t('total')}</th>{@render figures(totals)}</tr>
          </tfoot>
        {/if}
      </table>
    </div>
    {#if totals.requests}
      <p id="usage-sub" class="line muted tnum">
        {formatInt(totals.ok)} ok · {formatInt(totals.failed)}
        {t('failed')}{totals.unpriced ? ` · ${formatInt(totals.unpriced)} ${t('unpriced')}` : ''}
      </p>
    {/if}
  {:else}
    <h1>{t('events')}</h1>
    <!-- svelte-ignore a11y_no_noninteractive_tabindex (it scrolls sideways when it does not fit) -->
    <div class="scroll" role="group" aria-label={t('events')} tabindex="0">
      <table id="usage-events">
        <thead>
          <tr>
            <th scope="col">{t('time')}</th>
            <th scope="col">{t('state')}</th>
            <th scope="col">{t('model')}</th>
            <th scope="col" class="num">{t('tokens_in_out')}</th>
            <th scope="col" class="num">{t('duration')}</th>
            <th scope="col">{t('source')}</th>
          </tr>
        </thead>
        <tbody>
          {#each usage.data?.events ?? [] as event, i (i)}
            <tr class="usage-event">
              <td class="tnum time">{formatTs(event.ts)}</td>
              <td class={event.ok ? 'tone-ok' : 'tone-bad'}>{event.ok ? '✓ ok' : `✗ ${event.error_kind || t('error_short')}`}</td>
              <td class="foreign">
                <span translate="no">{event.provider}</span> ·
                {#if event.model}<span translate="no">{event.model}</span>{:else}{t('default_model')}{/if}{event.stream ? ' · stream' : ''}
              </td>
              <td class="num">{formatInt(event.prompt_tokens)}/{formatInt(event.completion_tokens)}</td>
              <td class="num duration">{formatMs(event.duration_ms)}</td>
              <td class="foreign" translate="no">{event.source}</td>
            </tr>
          {:else}
            <tr><td colspan="6" class="muted">{usage.data ? t('no_events') : t('loading')}</td></tr>
          {/each}
        </tbody>
      </table>
    </div>
  {/if}
  <p id="usage-status" class="line small tone-{usage.status.tone}" role="status">{usage.status.text}</p>
</div>

<style>
  .wide {
    grid-template-columns: minmax(0, 72rem);
  }
  .scroll {
    overflow-x: auto;
    background: var(--surface);
    border: 1px solid var(--line);
    border-radius: var(--radius);
  }
  table {
    inline-size: 100%;
    border-collapse: collapse;
  }
  th,
  td {
    padding: 0.45rem 0.75rem;
    text-align: start;
    vertical-align: top;
  }
  tr + tr > *,
  tbody > tr:first-child > *,
  tfoot > tr > * {
    border-block-start: 1px solid var(--line);
  }
  thead th {
    color: var(--muted);
    font-weight: 600;
  }
  tbody th {
    font-weight: 400;
  }
  tfoot > tr > * {
    font-weight: 600;
  }
  .num {
    text-align: end;
    white-space: nowrap;
  }
  .time {
    white-space: nowrap;
  }
  .foreign {
    min-inline-size: 7rem;
  }
</style>
