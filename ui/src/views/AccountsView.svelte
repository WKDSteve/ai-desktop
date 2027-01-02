<script lang="ts">
  // The accounts behind the participants: how much of their limits is used, and which one gets the next work.
  import { formatInt, formatTs } from '../lib/format.ts';
  import { STRATEGIES, type Account, type Window } from '../lib/hub.ts';
  import { hub } from '../lib/hub.svelte.ts';
  import { t, word } from '../lib/i18n.ts';
  import RuleForm from '../lib/RuleForm.svelte';
  import Words from '../lib/Words.svelte';

  const plan = $derived(hub.plan);
  // The choice of the person, until it is saved.
  let picked = $state<string | null>(null);
  const strategy = $derived(picked ?? plan?.strategy ?? '');
  const next = $derived(plan?.accounts.find((one) => one.usable));
  // The preset chosen in the list: the one in use until the person picks another.
  let chosen = $state<string | null>(null);
  const preset = $derived(
    chosen !== null && plan?.presets.includes(chosen) ? chosen : (plan?.preset ?? plan?.presets[0] ?? ''),
  );
  let name = $state('');
  /** One without a label is the account of its only participant. */
  const nameOf = (one: Account): string => one.account || one.participants[0]!.id;

  async function keep(event: SubmitEvent): Promise<void> {
    event.preventDefault();
    if (name.trim() && (await hub.preset('save', name.trim()))) name = '';
  }
  function apply(): void {
    picked = null;
    void hub.preset('apply', preset);
  }
  async function save(event: SubmitEvent): Promise<void> {
    event.preventDefault();
    await hub.setStrategy(strategy);
    picked = null;
  }
</script>

{#snippet bar(label: string, window: Window | null)}
  {#if window}
    <div class="window">
      <span>{label}</span>
      <meter min="0" max="100" value={window.used_percentage} aria-label={label}></meter>
      <span class="small tnum">
        {window.resets_at
          ? t('acc_resets', { n: formatInt(Math.round(window.used_percentage)), t: formatTs(window.resets_at) })
          : t('acc_empty')}
      </span>
    </div>
  {/if}
{/snippet}

<div class="view" id="accounts">
  <h1>{t('hub_accounts')}</h1>
  <p class="line muted">{t('acc_hint')}</p>
  <p id="accounts-status" class="line tone-{hub.status.tone}" role="status">{hub.status.text}</p>

  {#if plan}
    <form class="actions" id="strategy" onsubmit={(e) => void save(e)}>
      <div class="field">
        <label for="strategy-pick">{t('acc_strategy')}</label>
        <select id="strategy-pick" value={strategy} onchange={(e) => (picked = e.currentTarget.value)}>
          {#each STRATEGIES as one (one)}<option value={one}>{word('acc_s_', one.replaceAll('-', '_'))}</option>{/each}
        </select>
      </div>
      <button class="btn" disabled={strategy === plan.strategy}>{t('acc_strategy_save')}</button>
    </form>

    <form class="actions" id="presets" onsubmit={(e) => void keep(e)}>
      {#if plan.presets.length}
        <div class="field">
          <label for="preset-pick">{t('acc_preset')}</label>
          <select id="preset-pick" value={preset} onchange={(e) => (chosen = e.currentTarget.value)}>
            {#each plan.presets as one (one)}<option value={one}>{one}</option>{/each}
          </select>
        </div>
        <button class="btn" type="button" onclick={apply}>{t('acc_preset_apply')}</button>
        <button class="btn" type="button" onclick={() => void hub.preset('delete', preset)}>{t('acc_preset_delete')}</button>
      {/if}
      <div class="field">
        <label for="preset-name">{t('acc_preset_new')}</label>
        <input id="preset-name" bind:value={name} maxlength="40" required />
      </div>
      <button class="btn">{t('acc_preset_save')}</button>
    </form>

    <ol id="account-list">
      {#each plan.accounts as one (one.participants.map((p) => p.id).join(' '))}
        <li class="box foreign" data-id={one.participants[0]!.id}>
          <div class="head">
            <h2 translate="no">{nameOf(one)}</h2>
            {#if one === next}<strong>{t('acc_next')}</strong>{/if}
          </div>
          <p class="small muted">
            <span translate="no">{[one.provider, ...one.participants.map((p) => p.id)].join(' · ')}</span>
            {#if one.orchestrates}· {t('hub_holds')}{/if}
          </p>
          <p class={one.usable ? '' : 'tone-warn'}>
            {word('acc_', one.state)}{#if one.free_again}, {t('acc_until', { t: formatTs(one.free_again) })}{/if}
          </p>
          {@render bar(t('acc_five_hour'), one.five_hour)}
          {@render bar(t('acc_seven_day'), one.seven_day)}
          {#if one.reported}<p class="small muted">{t('acc_reported', { t: formatTs(one.reported) })}</p>{/if}
          <RuleForm id={one.participants[0]!.id} name={nameOf(one)} rule={one.rule} />
        </li>
      {:else}
        <li class="muted">{t('acc_none')}</li>
      {/each}
    </ol>
    <p class="line muted"><Words text="acc_how" values={{ command: 'ai-desktop hub-limits --settings' }} /></p>
  {:else if !hub.status.text}
    <p class="line muted">{t('loading')}</p>
  {/if}
</div>

<style>
  ol {
    display: grid;
    grid-template-columns: minmax(0, 1fr);
    gap: 0.5rem;
    margin: 0.75rem 0;
    padding: 0;
    list-style: none;
  }
  h2 {
    flex: 1 1 8rem;
    margin: 0;
    overflow-wrap: anywhere;
  }
  .box p {
    margin: 0 0 0.4rem;
  }
  .field {
    display: grid;
    grid-template-columns: minmax(0, 1fr);
    gap: 0.25rem;
    min-inline-size: 0;
  }
  .window {
    display: grid;
    grid-template-columns: 5rem minmax(4rem, 14rem) minmax(0, 1fr);
    align-items: center;
    gap: 0.25rem 0.75rem;
    margin-block-end: 0.4rem;
  }
  meter {
    inline-size: 100%;
  }
  @media (width < 40rem) {
    .window {
      grid-template-columns: 5rem minmax(0, 1fr);
    }
    .window .small {
      grid-column: 1 / -1;
    }
  }
</style>
