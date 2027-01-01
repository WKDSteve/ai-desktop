<script lang="ts">
  // The durable copy of the hub in a git repository of the person (docs/HUB.md "The archive").
  import { untrack } from 'svelte';
  import { formatTs } from './format.ts';
  import type { Archive } from './hub.ts';
  import { hub } from './hub.svelte.ts';
  import { t } from './i18n.ts';
  import Words from './Words.svelte';

  let { archive }: { archive: Archive } = $props();

  // What is typed stays while the page looks again: only another value on the server comes in, not the same one anew.
  const savedFolder = $derived(archive.folder);
  const savedName = $derived(archive.name);
  const savedTexts = $derived(archive.texts);
  let folder = $state(untrack(() => archive.folder));
  let name = $state(untrack(() => archive.name));
  let texts = $state(untrack(() => archive.texts));
  $effect(() => void (folder = savedFolder));
  $effect(() => void (name = savedName));
  $effect(() => void (texts = savedTexts));
  let busy = $state(false);

  async function save(event: SubmitEvent): Promise<void> {
    event.preventDefault();
    if (busy) return;
    busy = true;
    await hub.setArchive(archive.on ? { on: false } : { on: true, folder: folder.trim(), name: name.trim(), texts });
    busy = false;
  }
</script>

<h2 id="hub-archive-title">{t('archive_title')}</h2>
<form class="box archive" id="hub-archive" aria-labelledby="hub-archive-title" onsubmit={(e) => void save(e)}>
  {#if archive.on}
    <p class="foreign"><Words text="archive_on" values={{ folder: archive.folder, name: archive.name }} /></p>
    <p>{t(archive.texts ? 'archive_with_texts' : 'archive_no_texts')}</p>
    {#if archive.error}<p class="foreign tone-bad">{t('archive_error')}{archive.error}</p>{/if}
    <p class="small muted">
      {#if archive.busy}{t('archive_busy')}{:else if archive.saved}{t('archive_saved', { t: formatTs(archive.saved) })}{:else}{t('archive_not_yet')}{/if}
    </p>
  {:else}
    <p>{t('archive_hint')}</p>
    <label class="field">
      {t('archive_folder')}
      <input name="folder" required maxlength="1000" autocomplete="off" spellcheck="false" translate="no" bind:value={folder} />
    </label>
    <label class="field">
      {t('archive_name')}
      <input
        name="name"
        required
        maxlength="40"
        pattern="[a-z0-9]+(-[a-z0-9]+)*"
        autocomplete="off"
        spellcheck="false"
        translate="no"
        aria-describedby="hub-archive-name-hint"
        bind:value={name}
      />
    </label>
    <p class="small muted" id="hub-archive-name-hint">{t('archive_name_hint')}</p>
    <label class="check"><input type="checkbox" name="texts" aria-describedby="hub-archive-texts-hint" bind:checked={texts} /> {t('archive_texts')}</label>
    <p class="small muted" id="hub-archive-texts-hint">{t('archive_texts_hint')}</p>
  {/if}
  <div class="actions">
    {#if archive.on}<button type="button" class="btn" onclick={() => void hub.archiveNow()}>{t('archive_now')}</button>{/if}
    <button class="btn" disabled={busy}>{t(archive.on ? 'archive_stop' : 'archive_start')}</button>
  </div>
</form>

<style>
  .archive,
  .field {
    display: grid;
    grid-template-columns: minmax(0, 1fr);
    gap: 0.5rem;
    min-inline-size: 0;
  }
  p {
    margin: 0;
  }
</style>
