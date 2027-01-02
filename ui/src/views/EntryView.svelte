<script lang="ts">
  // A scheduled run: when it runs, what it asks, and what came of it (docs/SCHEDULE.md).
  import { untrack } from 'svelte';
  import { formatCost, formatInt, formatMs, formatTs } from '../lib/format.ts';
  import { t, word } from '../lib/i18n.ts';
  import ModelField from '../lib/ModelField.svelte';
  import { NEW_ENTRY, router } from '../lib/place.svelte.ts';
  import { isActive, schedule } from '../lib/schedule.svelte.ts';
  import Sections from '../lib/Sections.svelte';

  let section = $state('settings');

  let { id, onput }: { id: string; onput: (id: string) => void } = $props();
  // Of the id alone: a read writes what `show` looks at, and would start the next one.
  $effect(() => {
    const now = id;
    return untrack(() => schedule.show(now));
  });

  const entry = $derived(schedule.shown?.id === id ? schedule.shown : null);
  const form = $derived(schedule.forms[id]);
  const status = $derived(schedule.status?.id === id ? schedule.status.note : null);
  let saving = $state(false);

  async function save(event: SubmitEvent): Promise<void> {
    event.preventDefault();
    if (saving) return; // a double click is one entry
    saving = true;
    const which = id; // the props follow what is opened meanwhile
    const saved = await schedule.save(which);
    saving = false;
    const stillHere = router.place.kind === 'entry' && router.place.id === NEW_ENTRY;
    if (saved !== null && which === NEW_ENTRY && stillHere) router.go({ area: 'work', kind: 'entry', id: saved }, 'replace');
  }
  async function drop(): Promise<void> {
    const which = entry; // the props follow what is opened meanwhile
    if (which && (await schedule.drop(which))) onput(which.id);
  }
</script>

{#if form}
  <div class="view">
    <div class="head">
      <h1 class="foreign">{id === NEW_ENTRY ? t('s_new') : (entry?.name ?? form.name)}</h1>
      {#if entry}
        <button type="button" class="btn" id="s-run" onclick={() => void schedule.runOrStop(entry)}>{t(isActive(entry) ? 'stop' : 'run')}</button>
        <button type="button" class="btn" id="s-drop" onclick={() => void drop()}>{t('branch_discard')}</button>
      {/if}
    </div>
    {#if entry?.paused}<p class="line tone-warn">{t('s_paused')}</p>{/if}
    {#if entry?.missed}<p class="line tone-warn">{t('s_missed')}<span class="tnum">{entry.missed}</span></p>{/if}

    {#if entry}
      <Sections
        name="entry"
        label={t('sec_entry')}
        sections={[
          { id: 'settings', label: t('entry_settings') },
          { id: 'runs', label: t('runs') },
        ]}
        bind:current={section}
      />
    {/if}

    <div
      role={entry ? 'tabpanel' : undefined}
      id={entry ? 'entry-panel-settings' : undefined}
      aria-labelledby={entry ? 'entry-tab-settings' : undefined}
      hidden={entry != null && section !== 'settings'}
    >
      <form id="s-form" class="box" onsubmit={(e) => void save(e)}>
      <label>{t('s_name')} <input name="name" required bind:value={form.name} /></label>
      <label>{t('s_prompt')} <textarea name="prompt" required bind:value={form.prompt}></textarea></label>
      <label class="check"><input type="checkbox" name="source" bind:checked={form.source} /> {t('s_tasks')}</label>
      <div class="field">
        <span aria-hidden="true">{t('model')}</span>
        <ModelField id="s-model" name="model" label={t('model')} bind:value={form.model} placeholder={t('model_placeholder')} />
      </div>
      <div class="when">
        <label>{t('s_daily')} <input type="time" name="at" required bind:value={form.at} /></label>
        <label>{t('s_every')} <input type="number" name="minutes" min="15" max="1440" bind:value={form.minutes} /></label>
      </div>
      <label class="check"><input type="checkbox" name="enabled" bind:checked={form.enabled} /> {t('s_enabled')}</label>
      <div class="actions"><button class="btn main" disabled={saving}>{t('s_save')}</button></div>
    </form>
    <p id="s-status" class="line tone-{status?.tone ?? 'muted'}" role="status">{status?.text ?? ''}</p>
    </div>

    {#if entry}
      <div role="tabpanel" id="entry-panel-runs" aria-labelledby="entry-tab-runs" hidden={section !== 'runs'}>
      <h2>{t('runs')}</h2>
      <div id="s-runs">
        {#each entry.runs as run, i (i)}
          <article class="box foreign">
            <p class="small muted">
              <span class="tnum">{formatTs(run.when)}</span> · {word('status_', run.state)} · <span translate="no">{run.model}</span> ·
              <span class="tnum">{formatMs(run.duration_ms)}</span> · <span class="tnum">{formatInt(run.input_tokens + run.output_tokens)}</span>
              {t('tokens')} · <span class="tnum">{formatCost(run.usd)}</span> USD{run.error ? ` · ${run.error}` : ''}
            </p>
            <div class="text">{run.text}</div>
          </article>
        {:else}
          <p class="line muted">{t('no_runs')}</p>
        {/each}
      </div>
      </div>
    {/if}
  </div>
{/if}

<style>
  form,
  label:not(.check),
  .field,
  #s-runs {
    display: grid;
    grid-template-columns: minmax(0, 1fr);
    gap: 0.75rem;
  }
  label:not(.check),
  .field {
    gap: 0.25rem;
  }
  .when {
    display: flex;
    flex-wrap: wrap;
    gap: 0.75rem 1.5rem;
  }
  .text {
    white-space: pre-wrap;
  }
</style>
