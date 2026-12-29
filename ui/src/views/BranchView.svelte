<script lang="ts">
  // A branch an ended run left behind: how to take it over, and discarding it, which asks first.
  import { tick } from 'svelte';
  import { branches, branchId, type Branch } from '../lib/branches.svelte.ts';
  import { formatInt, formatTs } from '../lib/format.ts';
  import { t } from '../lib/i18n.ts';
  import Words from '../lib/Words.svelte';

  let { id }: { id: string } = $props();
  const branch = $derived(branches.list.find((one) => branchId(one) === id));
  const status = $derived(branches.status?.id === id ? branches.status.note : null);
  let dialog: HTMLDialogElement | undefined = $state();
  let said: HTMLElement | undefined = $state();

  function ask(): void {
    if (!dialog) return;
    dialog.returnValue = ''; // Escape keeps the answer of the time before
    dialog.showModal();
  }
  async function answered(one: Branch): Promise<void> {
    if (dialog?.returnValue !== 'discard') return;
    await branches.discard(one);
    await tick();
    said?.focus(); // its button is gone
  }
</script>

<div class="view" id="branch-detail">
  {#if branch}
    <div class="head">
      <h1 class="foreign" translate="no">{branch.subject}</h1>
      <button type="button" class="btn" id="branch-discard" onclick={ask}>{t('branch_discard')}</button>
    </div>
    <p class="line">
      {branch.unpushed ? t('branch_unpushed', { n: formatInt(branch.unpushed) }) : t('branch_pushed')} ·
      <span class="tnum">{formatTs(branch.when)}</span>
    </p>
    <p class="line muted">{t('kept_branch_hint')}</p>
    <section class="box foreign" aria-labelledby="take">
      <h2 id="take">{t('branch_take')}</h2>
      <p>{t('branch_take_push')}</p>
      <code translate="no">git -C "{branch.repo}" push origin {branch.branch}:main</code>
      <p>{t('branch_take_pick')}</p>
      <code translate="no">git -C "{branch.repo}" cherry-pick origin/main..{branch.branch}</code>
    </section>
    <dialog id="branch-dialog" aria-labelledby="branch-dialog-title" bind:this={dialog} onclose={() => void answered(branch)}>
      <h2 id="branch-dialog-title">{t('branch_discard_title')}</h2>
      <p class="foreign">
        <Words
          text={branch.unpushed ? 'branch_discard_text' : 'branch_discard_text_pushed'}
          values={{ branch: branch.branch, repo: branch.repo, n: branch.unpushed }}
        />
      </p>
      <form method="dialog" class="actions">
        <!-- svelte-ignore a11y_autofocus (the answer that changes nothing) -->
        <button class="btn" value="" autofocus>{t('branch_keep')}</button>
        <button class="btn danger" value="discard">{t('branch_discard')}</button>
      </form>
    </dialog>
  {:else}
    <h1>{t('kept_branch')}</h1>
  {/if}
  <p id="branches-status" class="line tone-{status?.tone ?? 'muted'}" role="status" tabindex="-1" bind:this={said}>{status?.text ?? ''}</p>
</div>

<style>
  code {
    display: block;
    margin-block: 0 0.75rem;
  }
  section h2 {
    margin-block-end: 0.5rem;
  }
  dialog {
    max-inline-size: min(32rem, calc(100vw - 2rem));
    padding: 1.25rem;
    background: var(--surface);
    color: var(--text);
    border: 1px solid var(--line);
    border-radius: var(--radius-lg);
    box-shadow: var(--shadow);
  }
  dialog::backdrop {
    background: var(--backdrop);
  }
</style>
