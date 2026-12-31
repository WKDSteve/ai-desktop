<script lang="ts">
  // The door of the hub for sessions on other computers (docs/HUB.md): what the person does once, and whether it is open.
  import { untrack } from 'svelte';
  import CopyButton from './CopyButton.svelte';
  import { serveCommand, type Door } from './hub.ts';
  import { hub } from './hub.svelte.ts';
  import { t } from './i18n.ts';
  import Words from './Words.svelte';

  let { door, enabled }: { door: Door; enabled: boolean } = $props();

  // What is typed stays while the page looks again: only another value on the server comes in, not the same one anew.
  const savedAddress = $derived(door.address);
  const savedPort = $derived(door.port);
  let address = $state(untrack(() => door.address));
  let port = $state(untrack(() => door.port));
  $effect(() => void (address = savedAddress));
  $effect(() => void (port = savedPort));
  let busy = $state(false);

  async function save(event: SubmitEvent): Promise<void> {
    event.preventDefault();
    if (busy) return;
    busy = true;
    await hub.setDoor(door.open ? { open: false } : { open: true, address: address.trim(), port });
    busy = false;
  }
</script>

<h2 id="hub-door-title">{t('door_title')}</h2>
<form class="box door" id="hub-door" aria-labelledby="hub-door-title" onsubmit={(e) => void save(e)}>
  {#if door.open}
    <p class="foreign">
      {#if door.listening}
        <Words text="door_open" values={{ address: door.address }} />
      {:else if door.error}
        <span class="tone-bad">{t('door_error')}{door.error}</span>
      {:else if !enabled}
        {t('door_hub_off')}
      {/if}
    </p>
    <p class="small muted">{t('door_next')}</p>
  {:else}
    <p>{t('door_hint')}</p>
    <ol>
      <li>
        {t('door_step_serve')}
        <code translate="no">{serveCommand(port)}</code>
        <CopyButton text={serveCommand(port)} label="door_copy" />
      </li>
      <li>
        <label class="field">
          {t('door_address')}
          <input
            type="url"
            name="address"
            required
            maxlength="300"
            pattern="https://.+"
            autocomplete="off"
            spellcheck="false"
            translate="no"
            aria-describedby="hub-door-hint"
            bind:value={address}
          />
        </label>
        <p class="small muted" id="hub-door-hint">{t('door_address_hint')}</p>
      </li>
    </ol>
    <label class="field">
      {t('door_port')}
      <input type="number" name="port" min="1024" max="65535" required bind:value={port} />
    </label>
  {/if}
  <div class="actions"><button class="btn" disabled={busy}>{t(door.open ? 'door_close' : 'door_let')}</button></div>
</form>

<style>
  .door,
  .field {
    display: grid;
    grid-template-columns: minmax(0, 1fr);
    gap: 0.5rem;
    min-inline-size: 0;
  }
  p {
    margin: 0;
  }
  ol {
    display: grid;
    grid-template-columns: minmax(0, 1fr);
    gap: 0.75rem;
    margin: 0;
    padding-inline-start: 1.25rem;
  }
  code {
    display: block;
    margin-block: 0.25rem 0.5rem;
    overflow-wrap: anywhere;
  }
  input[name='port'] {
    max-inline-size: 8rem;
  }
</style>
