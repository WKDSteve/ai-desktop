<script lang="ts">
  // A question to any backend, by hand.
  import Info from 'appkit-ui/Info.svelte';
  import { ask } from '../lib/ask.svelte.ts';
  import { backends } from '../lib/backends.svelte.ts';
  import { t } from '../lib/i18n.ts';
  import ModelField from '../lib/ModelField.svelte';
  import Output from '../lib/Output.svelte';

  let field: HTMLTextAreaElement | undefined = $state();
  export function focus(): void {
    field?.focus();
  }
  async function send(): Promise<void> {
    if (!(await ask.send())) field?.focus();
  }
</script>

<div class="view" id="ask">
  <h1>{t('new_question')}</h1>
  <div>
    <textarea
      id="ask-prompt"
      aria-label="Prompt"
      placeholder={t('prompt_placeholder')}
      bind:this={field}
      bind:value={ask.prompt}
      aria-invalid={ask.error ? 'true' : undefined}
      aria-describedby={ask.error ? 'ask-prompt-error' : undefined}
    ></textarea>
    <p id="ask-prompt-error" class="field-error line" hidden={!ask.error}>{ask.error}</p>
  </div>
  <div class="actions model">
    <ModelField id="ask-model" label={t('model')} bind:value={ask.model} placeholder={t('model_placeholder')} />
    <!-- Made of the names of models and providers: a translation of the page leaves it alone. -->
    <span translate="no"><Info hint={t('ask_hint')} label={t('ask_hint_label')} /></span>
    <button type="button" class="btn main" id="ask-send" disabled={ask.busy} onclick={() => void send()}>{t('send')}</button>
    <button type="button" class="btn" id="ask-stop" disabled={!ask.busy} onclick={() => ask.stop()}>{t('stop')}</button>
  </div>
  {#if backends.incomplete.length}
    <!-- The list then holds only the built-in suggestions of that backend. -->
    <p id="ask-model-errors" class="line small tone-warn" role="status">
      {t('model_list_incomplete')} <span translate="no">{backends.incomplete.join(' · ')}</span>
    </p>
  {/if}
  <p id="ask-status" class="line tone-{ask.status.tone}" role="status">{ask.status.text}</p>
  {#if ask.output}
    <h2>{t('answer')}</h2>
    <Output id="ask-output" label={t('answer')} text={ask.output} />
  {/if}
</div>

<style>
  .model {
    align-items: center;
  }
</style>
