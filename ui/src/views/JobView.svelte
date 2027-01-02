<script lang="ts">
  // A job: its text to look at and change, the run, what came of it.
  import { tick, untrack } from 'svelte';
  import { t } from '../lib/i18n.ts';
  import { jobs } from '../lib/jobs.svelte.ts';
  import ModelField from '../lib/ModelField.svelte';
  import Output from '../lib/Output.svelte';
  import { router } from '../lib/place.svelte.ts';
  import Sections from '../lib/Sections.svelte';
  import Words from '../lib/Words.svelte';

  let section = $state('input');

  let { id, onput }: { id: string; onput: (id: string) => void } = $props();
  const job = untrack(() => jobs.open(id));
  $effect(() => untrack(() => job.show()));

  const now = $derived(job.now);
  let yes: HTMLButtonElement | undefined = $state();
  let answered: HTMLElement | undefined = $state();

  async function run(): Promise<void> {
    if (!(await job.run())) return;
    await tick();
    yes?.focus(); // the question of a private area
  }
  async function answer(what: 'accept' | 'reject'): Promise<void> {
    await job.answerImage(what);
    if (router.place.kind === 'job') answered?.focus();
  }
  async function putAway(): Promise<void> {
    await job.dismiss();
    onput(job.id); // not the prop: by now it is the id of what was opened meanwhile
  }
</script>

{#if now}
  <div class="view" id="job-detail">
    <div class="head">
      <h1 class="foreign">{now.title}</h1>
      <button type="button" class="btn" id="job-dismiss" onclick={() => void putAway()}>{t('dismiss')}</button>
    </div>
    <p id="job-status" class="line tone-{job.status.tone}" role="status">{job.status.text}</p>

    <Sections
      name="job"
      label={t('sec_job')}
      sections={[
        { id: 'input', label: t('job') },
        { id: 'result', label: t('result') },
      ]}
      bind:current={section}
    />

    <div role="tabpanel" id="job-panel-input" aria-labelledby="job-tab-input" hidden={section !== 'input'}>
    {#if now.status === 'needs_confirmation'}
      <div class="box ask-back" id="job-confirm">
        <p id="job-confirm-text" class="foreign">
          <Words text="job_private_question" values={{ area: now.area, model: now.model || jobs.defaultModel }} />
        </p>
        <button type="button" class="btn" id="job-confirm-send" bind:this={yes} disabled={job.submitting} onclick={() => void job.run(true)}
          >{t('job_send_anyway')}</button
        >
      </div>
    {/if}

    <h2 id="job-text">{t('job_text')}</h2>
    <textarea id="job-markdown" aria-labelledby="job-text" readonly={job.busy} bind:value={job.text}></textarea>
    <div class="actions">
      <ModelField
        id="job-model"
        label={t('job_model')}
        bind:value={job.model}
        placeholder={t('job_model_placeholder', { model: jobs.defaultModel })}
      />
      <button type="button" class="btn main" id="job-run" disabled={job.submitting || job.busy || job.missing} onclick={() => void run()}>{t('run')}</button>
      <button type="button" class="btn" id="job-stop" disabled={!job.busy} onclick={() => void job.stop()}>{t('stop')}</button>
    </div>

    {#if now.image || now.image_error}
      <div id="job-image">
        {#if job.imageUrl}
          <div id="job-image-ask">
            <img id="job-image-view" src={job.imageUrl} alt={now.markdown?.trim()} />
            <p id="job-image-hint" class="line small muted">{t('image_hint')}</p>
            <div class="actions">
              <button type="button" class="btn main" aria-describedby="job-image-hint" disabled={job.answering} onclick={() => void answer('accept')}
                >{t('image_accept')}</button
              >
              <button type="button" class="btn" disabled={job.answering} onclick={() => void answer('reject')}>{t('image_reject')}</button>
            </div>
          </div>
        {/if}
        <p id="job-image-status" class="line tone-{job.imageNote.tone}" role="status" tabindex="-1" bind:this={answered}>{job.imageNote.text}</p>
      </div>
    {/if}
    </div>

    <div role="tabpanel" id="job-panel-result" aria-labelledby="job-tab-result" hidden={section !== 'result'}>
    <h2>{t('result')}</h2>
    {#if now.output}
      <Output id="job-output" label={t('result')} text={now.output + (now.output_truncated ? '\n' + t('job_output_truncated') : '')} />
    {:else}
      <p class="line muted">{t('no_result')}</p>
    {/if}
    </div>
  </div>
{/if}

<style>
  #job-image,
  #job-image-ask {
    display: grid;
    gap: 0.6rem;
  }
  img {
    display: block;
    inline-size: min(100%, 14rem);
    aspect-ratio: 1;
  }
</style>
