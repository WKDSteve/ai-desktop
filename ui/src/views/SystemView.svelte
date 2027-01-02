<script lang="ts">
  // What the server is connected to: the event stream, the backends, the machines of the pool.
  import { untrack } from 'svelte';
  import { everyWhileVisible } from 'appkit-ui/visible';
  import { backends } from '../lib/backends.svelte.ts';
  import Dot from '../lib/Dot.svelte';
  import { events } from '../lib/events.svelte.ts';
  import { formatInt, formatTs } from '../lib/format.ts';
  import { t, word } from '../lib/i18n.ts';
  import { machines, type Machine } from '../lib/machines.svelte.ts';
  import Sections from '../lib/Sections.svelte';

  let section = $state('connection');

  // Each read starts testing (nvim, and ssh behind it): only while this view is seen, once a minute.
  $effect(() => {
    untrack(() => void machines.load());
    return everyWhileVisible(60_000, () => machines.load());
  });

  const TONES: Record<string, 'ok' | 'warn' | 'bad'> = { online: 'ok', asleep: 'warn', offline: 'bad' };
  /** `free` only if it answers; an open chat may be idle. */
  function doing({ current, state }: Machine): string {
    const { what, repo, since } = current ?? {};
    const text = what === 'busy' || what === 'chat' ? t(`m_${what}`, { t: formatTs(since) }) : what;
    return [text, repo].filter(Boolean).join(' · ') || (state === 'online' ? t('m_idle') : '–');
  }
</script>

<div class="view" id="system">
  <h1>{t('system')}</h1>

  <Sections
    name="system"
    label={t('sec_system')}
    sections={[
      { id: 'connection', label: t('connection') },
      { id: 'machines', label: t('machines') },
    ]}
    bind:current={section}
  />

  <div role="tabpanel" id="system-panel-connection" aria-labelledby="system-tab-connection" hidden={section !== 'connection'}>
    <h2>{t('connection')}</h2>
    <p class="line row">
      <Dot tone={{ connecting: 'muted', connected: 'ok', disconnected: 'bad' }[events.state] as 'ok'} />
      {t(events.state)}
    </p>

    <h2>{t('backends')}</h2>
    {#if backends.unreachable}
      <p class="line tone-bad">{t('unreachable')}</p>
    {:else}
      <ul id="backends-list">
        {#each backends.list ?? [] as backend (backend.id)}
          <li class="row" data-backend={backend.id}>
            <Dot tone={backend.state === 'none' ? 'muted' : backend.state} />
            <strong translate="no">{backend.name}</strong>
            <span class="foreign {backend.state === 'warn' ? 'tone-warn' : 'muted'}">{backend.text}</span>
          </li>
        {/each}
      </ul>
    {/if}
  </div>

  <div role="tabpanel" id="system-panel-machines" aria-labelledby="system-tab-machines" hidden={section !== 'machines'}>
    <h2>{t('machines')}</h2>
    {#if machines.list?.length}
      <ul id="machines-list">
        {#each machines.list as machine, i (i)}
          <li class="row">
            <Dot tone={TONES[machine.state] ?? 'muted'} />
            <strong translate="no">{machine.label}</strong>
            <span>{word('m_', machine.state)}</span>
            <span class="muted">{doing(machine)}</span>
            {#if machine.stats?.runs_7d !== undefined}
              <span class="muted small tnum"
                >{machine.stats.green_7d === undefined
                  ? t('m_runs_only', { n: formatInt(machine.stats.runs_7d) })
                  : t('m_runs', { n: formatInt(machine.stats.runs_7d), g: formatInt(machine.stats.green_7d) })}</span
              >
            {/if}
          </li>
        {/each}
      </ul>
    {:else}
      <p class="line muted">{machines.asked ? t('machines_none') : t('loading')}</p>
    {/if}
  </div>
</div>

<style>
  ul {
    display: grid;
    gap: 0.5rem;
    margin: 0;
    padding: 0;
    list-style: none;
  }
  .row {
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    gap: 0.25rem 0.6rem;
  }
</style>
