<script lang="ts">
  // The area of the work: the one list in the side bar, what was opened in the middle, its facts on the right.
  import { shellOf, type ShellView } from 'appkit-ui/shell';
  import TabGone from 'appkit-ui/TabGone.svelte';
  import { branches, branchId } from '../lib/branches.svelte.ts';
  import { formatCost, formatInt, formatTs } from '../lib/format.ts';
  import { shellText, t } from '../lib/i18n.ts';
  import { jobs } from '../lib/jobs.svelte.ts';
  import { hrefOf, NEW_ENTRY, router, type Place, type ThingKind } from '../lib/place.svelte.ts';
  import { schedule } from '../lib/schedule.svelte.ts';
  import { sortWork, type Section } from '../lib/work.ts';
  import WorkRow from '../lib/WorkRow.svelte';
  import Words from '../lib/Words.svelte';
  import AskView from './AskView.svelte';
  import BranchView from './BranchView.svelte';
  import EntryView from './EntryView.svelte';
  import JobView from './JobView.svelte';

  let {
    place,
    label,
    gone,
    onclose,
    askView = $bindable(),
  }: {
    place: Extract<Place, { area: 'work' }>;
    /** The name of what is open. */
    label: string;
    /** It is not there any more. */
    gone: boolean;
    /** The tab of a thing is closed: by then something else may be open. */
    onclose: (kind: ThingKind, id: string) => void;
    askView?: AskView | undefined;
  } = $props();

  const shell = shellOf();
  const work = $derived(sortWork(jobs.list, schedule.entries, branches.list.map((branch) => ({ id: branchId(branch), branch }))));
  const EMPTY = { needs: 'needs_empty', running: 'running_empty', planned: 'planned_empty', ended: 'ended_empty' } as const;

  const job = $derived(place.kind === 'job' ? jobs.open(place.id).now : null);
  const entry = $derived(place.kind === 'entry' && schedule.shown?.id === place.id ? schedule.shown : null);
  const branch = $derived(place.kind === 'branch' ? branches.list.find((one) => branchId(one) === place.id) : undefined);
  const kept = $derived(place.kind === 'job' ? branches.ofJob(place.id) : undefined);

  const view: ShellView = $derived({
    id: 'work',
    label,
    side: {
      label: t('work'),
      sections: [
        { id: 'needs', label: t('needs_you'), count: work.needs.length, content: needs },
        { id: 'running', label: t('now_running'), count: work.running.length, content: running },
        { id: 'planned', label: t('planned'), count: work.planned.length, content: planned },
        { id: 'ended', label: t('ended'), count: work.ended.length, content: ended },
      ],
    },
    ...(job || entry || branch ? { aside: { label: t('details'), content: details } } : {}),
    start: { aside: true },
  });
  $effect(() => shell?.show(view));
</script>

{#snippet rows(section: Section)}
  {#if work[section].length}
    <ul class="work" data-list={section}>
      {#each work[section] as item (item.kind + item.id)}<WorkRow {item} />{/each}
    </ul>
  {:else}
    <p class="empty">{t(EMPTY[section])}</p>
  {/if}
{/snippet}
{#snippet needs()}
  {@render rows('needs')}
  {#if !work.needs.length && !jobs.list.length}<p class="empty">{t('jobs_hint')}</p>{/if}
  {#if branches.problems.length}<p class="empty tone-warn foreign">{t('branch_problem')}{branches.problems.join(' · ')}</p>{/if}
{/snippet}
{#snippet running()}{@render rows('running')}{/snippet}
{#snippet planned()}
  {@render rows('planned')}
  <p class="new">
    <a
      href={hrefOf({ area: 'work', kind: 'entry', id: NEW_ENTRY })}
      onclick={(e) => {
        if (e.ctrlKey || e.metaKey || e.shiftKey || e.altKey) return;
        e.preventDefault();
        router.go({ area: 'work', kind: 'entry', id: NEW_ENTRY });
        if (shell && shell.width !== 'wide') shell.set('side', false);
      }}>+ {t('s_new')}</a
    >
  </p>
{/snippet}
{#snippet ended()}{@render rows('ended')}{/snippet}

{#snippet details()}
  <div class="details">
    {#if job}
      <h3>{t('run_details')}</h3>
      <dl class="facts" id="job-meta">
        <dt>{t('d_model')}</dt>
        <dd translate="no">{job.model || jobs.defaultModel || '–'}</dd>
        {#if job.runner}
          <dt>{t('d_runner')}</dt>
          <!-- Claude Code with the brief (its versions), or one answer of a model; and why, when it fell back. -->
          <dd id="job-runner">
            {#if job.runner === 'claude-code' && job.brief}
              <Words
                text="job_runner_agent"
                values={{ brief: job.brief.brief_version, contract: job.brief.contract_schema, engine: job.brief.engine_version || '?' }}
              />
            {:else if job.runner === 'model'}
              <Words text="job_runner_model" values={{ model: job.model }} />
            {/if}
          </dd>
        {/if}
        <dt>{t('d_task')}</dt>
        <dd translate="no">{job.task_id}</dd>
        <dt>{t('d_area')}</dt>
        <dd><span translate="no">{job.area}</span>{job.private ? ` · ${t('is_private')}` : ''}</dd>
        <dt>{t('d_source')}</dt>
        <dd translate="no">{job.source}</dd>
        <dt>{t('d_kind')}</dt>
        <dd translate="no">{job.kind}</dd>
        <dt>{t('d_created')}</dt>
        <dd class="tnum">{formatTs(job.created)}</dd>
      </dl>
      {#if job.note}<p id="job-note">{job.note}</p>{/if}
      <h3>{t('kept_branch')}</h3>
      {#if kept}
        <p><a href={hrefOf({ area: 'work', kind: 'branch', id: branchId(kept) })} translate="no">{kept.branch}</a></p>
      {:else}
        <p class="muted">{t('kept_branch_none')}</p>
      {/if}
    {:else if entry}
      <h3>{t('o_schedule')}</h3>
      <dl class="facts" id="entry-meta">
        <dt>{t('d_next')}</dt>
        <dd class="tnum">{entry.next || t('s_off')}</dd>
        <dt>{t('d_month')}</dt>
        <dd>{t('s_sum', { month_runs: formatInt(entry.month_runs), usd: formatCost(entry.month_usd), month_unknown: formatInt(entry.month_unknown) })}</dd>
      </dl>
    {:else if branch}
      <h3>{t('kept_branch')}</h3>
      <dl class="facts" id="branch-meta">
        <dt>{t('d_repo')}</dt>
        <dd translate="no">{branch.repo}</dd>
        <dt>{t('d_branch')}</dt>
        <dd translate="no">{branch.branch}</dd>
        <dt>{t('d_commits')}</dt>
        <dd>{branch.unpushed ? t('branch_unpushed', { n: formatInt(branch.unpushed) }) : t('branch_pushed')}</dd>
        <dt>{t('d_when')}</dt>
        <dd class="tnum">{formatTs(branch.when)}</dd>
      </dl>
    {/if}
  </div>
{/snippet}

{#if place.kind === 'ask'}
  <AskView bind:this={askView} />
{:else if gone}
  <div class="view">
    <h1 class="foreign">{label}</h1>
    <TabGone {label} t={shellText} onclose={() => 'id' in place && onclose(place.kind, place.id)} />
  </div>
{:else}
  {#key place.id}
    {#if place.kind === 'job'}
      <JobView id={place.id} onput={(id) => onclose('job', id)} />
    {:else if place.kind === 'entry'}
      <EntryView id={place.id} onput={(id) => onclose('entry', id)} />
    {:else}
      <BranchView id={place.id} />
    {/if}
  {/key}
{/if}

<style>
  .work {
    margin: 0;
    padding: 0 0 0.25rem;
    list-style: none;
  }
  .empty,
  .new {
    margin: 0;
    padding: 0.15rem 0.75rem 0.5rem 1.6rem;
    font-size: 0.85rem;
  }
  .empty:not(.tone-warn) {
    color: var(--muted);
  }
  a {
    color: var(--accent);
  }
  .new a {
    display: inline-flex;
    align-items: center;
    min-block-size: 24px;
  }
  .details {
    display: grid;
    gap: 0.75rem;
    padding: 0.75rem;
    overflow-wrap: anywhere;
  }
  .details h3,
  .details p {
    margin: 0;
  }
  @media (pointer: coarse) {
    .new a {
      min-block-size: 44px;
    }
  }
</style>
