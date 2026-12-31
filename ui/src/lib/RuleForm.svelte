<script lang="ts">
  // The rule of one account: its threshold, its place in the order, and the times it may be used.
  import { tick, untrack } from 'svelte';
  import { copyOf, DAYS, daysText, type Rule } from './hub.ts';
  import { hub } from './hub.svelte.ts';
  import { LOCALE, t } from './i18n.ts';

  let { id, name, rule }: { id: string; name: string; rule: Rule } = $props();

  // 1 January 2024 was a Monday.
  const names = new Intl.DateTimeFormat(LOCALE, { weekday: 'short', timeZone: 'UTC' });
  const dayName = (day: number): string => names.format(new Date(Date.UTC(2024, 0, day)));

  // Follows the rule of the server while it is closed: what comes in later does not overwrite what is being typed.
  let open = $state(false);
  let form = $state<Rule>(untrack(() => copyOf(rule)));
  $effect(() => {
    if (!open) form = copyOf(rule);
  });
  let busy = $state(false);
  let box: HTMLFormElement | undefined = $state();

  const summary = $derived(
    [
      rule.threshold < 100 ? `${rule.threshold} %` : '',
      ...rule.times.map((time) => `${daysText(time.days, dayName)} ${time.from}–${time.to}`),
    ].filter(Boolean),
  );

  function toggleDay(at: number, day: number, on: boolean): void {
    const time = form.times[at]!;
    time.days = DAYS.filter((one) => (one === day ? on : time.days.includes(one)));
  }
  async function add(): Promise<void> {
    form.times.push({ days: [...DAYS], from: '00:00', to: '00:00' });
    await tick();
    box?.querySelector<HTMLElement>('fieldset:last-of-type input')?.focus();
  }
  async function remove(at: number): Promise<void> {
    form.times.splice(at, 1);
    await tick();
    box?.querySelector<HTMLElement>('.add-time')?.focus(); // its button is gone
  }
  async function save(event: SubmitEvent): Promise<void> {
    event.preventDefault();
    const missing = form.times.findIndex((time) => !time.days.length);
    if (missing >= 0) box?.querySelectorAll('fieldset')[missing]?.querySelector('input')?.focus();
    if (busy || missing >= 0) return;
    busy = true;
    await hub.setRule(id, form);
    busy = false;
  }
</script>

<details bind:open>
  <summary>{t('acc_rule')}{summary.length ? ': ' + summary.join(' · ') : ''}<span class="sr-only"> ({name})</span></summary>
  <form aria-label="{t('acc_rule')}: {name}" bind:this={box} onsubmit={(e) => void save(e)}>
    <label class="field">
      {t('acc_threshold')}
      <input type="number" name="threshold" min="1" max="100" required bind:value={form.threshold} />
    </label>
    <label class="field">
      {t('acc_order')}
      <input type="number" name="order" min="1" max="99" required bind:value={form.order} />
    </label>
    <p>{t('acc_times')}</p>
    {#each form.times as time, at (at)}
      <fieldset>
        <legend>{t('acc_time', { n: at + 1 })}</legend>
        <div class="days">
          {#each DAYS as day (day)}
            <label class="check">
              <input type="checkbox" checked={time.days.includes(day)} onchange={(e) => toggleDay(at, day, e.currentTarget.checked)} />
              {dayName(day)}
            </label>
          {/each}
        </div>
        {#if !time.days.length}<p class="tone-bad" role="alert">{t('acc_day_missing')}</p>{/if}
        <div class="actions">
          <label>{t('acc_from')} <input type="time" required bind:value={time.from} /></label>
          <label>{t('acc_to')} <input type="time" required bind:value={time.to} /></label>
          <button type="button" class="btn" onclick={() => void remove(at)}>{t('acc_time_remove', { n: at + 1 })}</button>
        </div>
      </fieldset>
    {/each}
    {#if form.times.length}<p class="small muted">{t('acc_next_day')}</p>{/if}
    <div class="actions">
      <button type="button" class="btn add-time" disabled={form.times.length >= 14} onclick={() => void add()}>{t('acc_time_add')}</button>
      <button class="btn main" disabled={busy}>{t('acc_save')}</button>
    </div>
  </form>
</details>

<style>
  form {
    display: grid;
    grid-template-columns: minmax(0, 1fr);
    gap: 0.75rem;
    padding-block-start: 0.75rem;
  }
  p {
    margin: 0;
  }
  summary {
    min-block-size: 1.5rem;
    overflow-wrap: anywhere;
    cursor: pointer;
  }
  .field {
    display: grid;
    grid-template-columns: minmax(0, 1fr);
    gap: 0.25rem;
  }
  .field input {
    max-inline-size: 8rem;
  }
  fieldset {
    min-inline-size: 0;
    margin: 0;
    padding: 0.5rem 0.75rem 0.75rem;
    border: 1px solid var(--line);
    border-radius: var(--radius-lg);
  }
  .days {
    display: flex;
    flex-wrap: wrap;
    gap: 0 1rem;
  }
</style>
