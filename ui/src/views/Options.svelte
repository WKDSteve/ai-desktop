<script lang="ts">
  // All settings of the page in one float.
  import { floatingIn } from 'appkit-ui/floating';
  import OptionsFloat from 'appkit-ui/OptionsFloat.svelte';
  import { shellText, t } from '../lib/i18n.ts';
  import { modelRule } from '../lib/rule.svelte.ts';
  import { schedule } from '../lib/schedule.svelte.ts';
  import { settings } from '../lib/settings.svelte.ts';

  let { page = $bindable(), onclose }: { page: string | null; onclose: () => void } = $props();
  const float = floatingIn('ai-desktop.floats');
  let current = $state<string | undefined>('models');
  $effect(() => {
    if (page !== null) current = page;
  });
  const switched = $derived(schedule.status?.id === '' ? schedule.status.note : null);
</script>

{#snippet models()}
  <!-- The general rule about AI models (docs/MODEL-RULE.md). -->
  <form
    id="rule-form"
    onsubmit={(e) => {
      e.preventDefault();
      void modelRule.save();
    }}
  >
    <label for="rule-text">{t('rule_title')}</label>
    <div class="actions">
      <input
        id="rule-text"
        maxlength="2000"
        autocomplete="off"
        placeholder={t('rule_placeholder')}
        bind:value={modelRule.text}
        oninput={() => modelRule.typed()}
      />
      <button class="btn main">{t('s_save')}</button>
    </div>
    <p id="rule-state" class="line tone-{modelRule.state.tone}" role="status">{modelRule.state.text}</p>
    <p class="line small muted">{t('rule_hint')}</p>
  </form>
{/snippet}
{#snippet jobSettings()}
  <div class="page">
    <label class="check"
      ><input
        type="checkbox"
        id="jobs-enabled"
        bind:checked={settings.accept}
        disabled={settings.acceptLocked}
        onchange={() => {
          settings.touch('accept');
          void settings.save('jobs');
        }}
      />
      {t('jobs_accept')}</label
    >
    <label for="private-areas">{t('private_areas')}</label>
    <input
      id="private-areas"
      spellcheck="false"
      autocomplete="off"
      placeholder={t('private_areas_placeholder')}
      bind:value={settings.areas}
      disabled={settings.areasLocked}
      oninput={() => settings.touch('areas')}
      onchange={() => void settings.save('private_areas')}
    />
    <p id="job-settings-status" class="line small tone-{settings.status.tone}" role="status">{settings.status.text}</p>
  </div>
{/snippet}
{#snippet scheduleSettings()}
  <div class="page">
    <label class="check"
      ><input type="checkbox" id="s-on" checked={schedule.enabled} onchange={(e) => void schedule.switchAll(e.currentTarget.checked)} />
      {t('s_on')}</label
    >
    <p class="line small tone-{switched?.tone ?? 'muted'}" role="status">{switched?.text ?? ''}</p>
  </div>
{/snippet}

<OptionsFloat
  open={page !== null}
  title={t('options')}
  bind:current
  pages={[
    { id: 'models', label: t('rule_title'), content: models },
    { id: 'jobs', label: t('o_jobs'), content: jobSettings },
    { id: 'schedule', label: t('o_schedule'), content: scheduleSettings },
  ]}
  t={shellText}
  {float}
  {onclose}
/>

<style>
  form,
  .page {
    display: grid;
    gap: 0.6rem;
    max-inline-size: 30rem;
  }
  form input {
    flex: 1 1 14rem;
    min-inline-size: 0;
  }
</style>
