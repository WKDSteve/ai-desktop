<script lang="ts">
  // The hub: whether it is on, who takes part, who holds the role, and the last messages (docs/HUB.md).
  import { tick } from 'svelte';
  import ArchiveForm from '../lib/ArchiveForm.svelte';
  import CopyButton from '../lib/CopyButton.svelte';
  import { formatInt, formatTs } from '../lib/format.ts';
  import DoorForm from '../lib/DoorForm.svelte';
  import { mcpConfig, SECRET_ENV, URL_ENV, waitingFor } from '../lib/hub.ts';
  import { hub } from '../lib/hub.svelte.ts';
  import { t, word } from '../lib/i18n.ts';
  import Sections from '../lib/Sections.svelte';
  import Words from '../lib/Words.svelte';

  let section = $state('settings');

  const PROVIDERS = ['claude', 'openai', 'gemini', 'local', 'other'];
  const data = $derived(hub.data);
  // A session on another computer comes in by the door.
  const afar = $derived(
    (data?.remote.open && data.participants.find((p) => p.id === hub.secret?.id)?.remote_ok && data.remote.address) || '',
  );
  const config = $derived(mcpConfig(afar || location.origin));

  // The choice of the person, until the role is given or changes under it.
  let picked = $state<string | null>(null);
  const holder = $derived(data?.orchestrator ?? '');
  const choice = $derived(picked ?? holder);

  let form = $state({ id: '', provider: 'claude', name: '', account: '', private_ok: false, remote_ok: false });
  let busy = $state(false);
  let secretTitle: HTMLElement | undefined = $state();
  let statusLine: HTMLElement | undefined = $state();

  /** A box shows what the server has, also when it refused the change. */
  async function toggle(box: HTMLInputElement, change: (on: boolean) => Promise<void>, now: () => boolean | undefined): Promise<void> {
    await change(box.checked);
    box.checked = now() ?? box.checked;
  }
  /** The secret is what comes next: the focus goes to it. */
  async function toSecret(made: boolean): Promise<void> {
    if (!made) return;
    await tick();
    secretTitle?.focus();
  }
  async function add(event: SubmitEvent): Promise<void> {
    event.preventDefault();
    if (busy) return; // a double click is one participant
    busy = true;
    const { id, provider, name, account, private_ok, remote_ok } = form;
    const made = await hub.add({ id: id.trim(), provider, name: name.trim(), account: account.trim(), private_ok, remote_ok });
    busy = false;
    if (made) form = { id: '', provider, name: '', account: '', private_ok: false, remote_ok: false };
    await toSecret(made);
  }
  // With somebody there to report, the role is handed over; else it is given.
  const canHandOver = $derived(holder !== '' && choice !== '');
  async function giveRole(event: SubmitEvent): Promise<void> {
    event.preventDefault();
    const given = choice;
    await (canHandOver ? hub.askHandover(given) : hub.assign(given));
    if (picked === given) picked = null; // else another one was picked meanwhile
  }
  async function assignNow(): Promise<void> {
    const given = choice;
    await hub.assign(given);
    if (picked === given) picked = null;
    await tick();
    statusLine?.focus(); // its button is gone
  }
  async function cancelHandover(): Promise<void> {
    await hub.askHandover(null);
    await tick();
    statusLine?.focus();
  }
  const wish = $derived(data?.request);
  // What the person read is what is given, also when another session asks meanwhile.
  async function answerRequest(to: string | null): Promise<void> {
    if (to === null) await hub.declineRole();
    else await (holder ? hub.askHandover(to) : hub.assign(to));
    await tick();
    statusLine?.focus(); // its buttons are gone
  }
  async function done(): Promise<void> {
    hub.secret = null;
    await tick();
    statusLine?.focus(); // its button is gone
  }

  // A new secret and removing cannot be taken back: one question for both.
  let dialog: HTMLDialogElement | undefined = $state();
  let asked = $state<{ what: 'renew' | 'remove'; id: string }>({ what: 'renew', id: '' });
  function ask(what: 'renew' | 'remove', id: string): void {
    if (!dialog) return;
    asked = { what, id };
    dialog.returnValue = ''; // Escape keeps the answer of the time before
    dialog.showModal();
  }
  async function answered(): Promise<void> {
    if (dialog?.returnValue !== 'yes') return;
    const { what, id } = asked;
    if (what === 'renew') return toSecret(await hub.renew(id));
    await hub.remove(id);
    await tick();
    statusLine?.focus(); // its button is gone
  }
</script>

<div class="view" id="hub">
  <h1>{t('hub')}</h1>
  <p class="line muted">{t('hub_hint')}</p>
  <p id="hub-status" class="line tone-{hub.status.tone}" role="status" tabindex="-1" bind:this={statusLine}>{hub.status.text}</p>

  {#if data}
    {#if data.log_error}<p class="line tone-bad" role="alert">{t('hub_log_error')}<span class="foreign">{data.log_error}</span></p>{/if}

    {#if hub.secret}
      <section class="box new" id="hub-secret" aria-labelledby="hub-secret-title">
        <h2 id="hub-secret-title" tabindex="-1" bind:this={secretTitle}><Words text="hub_secret_title" values={{ id: hub.secret.id }} /></h2>
        <p>{t('hub_secret_once')}</p>
        <code translate="no">{hub.secret.value}</code>
        <CopyButton text={hub.secret.value} label="hub_copy_secret" />
        <p class="after"><Words text="hub_secret_use" values={{ name: SECRET_ENV }} /></p>
        <pre class="foreign" translate="no">{config}</pre>
        {#if afar}<p><Words text="hub_secret_afar" values={{ name: URL_ENV, address: afar }} /></p>{/if}
        <p><Words text="hub_secret_wake" values={{ command: 'ai-desktop hub-wait --settings' }} /></p>
        <div class="actions">
          <CopyButton text={config} label="hub_copy_config" />
          <button type="button" class="btn main" onclick={() => void done()}>{t('hub_secret_done')}</button>
        </div>
      </section>
    {/if}

    <Sections
      name="hub"
      label={t('sec_hub')}
      sections={[
        { id: 'settings', label: t('hub_settings') },
        { id: 'role', label: t('hub_role') },
        { id: 'participants', label: t('hub_participants') },
      ]}
      bind:current={section}
    />

    <div role="tabpanel" id="hub-panel-settings" aria-labelledby="hub-tab-settings" hidden={section !== 'settings'}>
      <div>
        <label class="check">
          <input type="checkbox" id="hub-enabled" checked={data.enabled} onchange={(e) => void toggle(e.currentTarget, (enabled) => hub.set({ enabled }), () => hub.data?.enabled)} />
          {t('hub_on')}
        </label>
        <label class="check">
          <input type="checkbox" id="hub-log-text" checked={data.log_text} onchange={(e) => void toggle(e.currentTarget, (log_text) => hub.set({ log_text }), () => hub.data?.log_text)} />
          {t('hub_log_text')}
        </label>
        <label class="check">
          <input type="checkbox" id="hub-chat-confirm" aria-describedby="hub-chat-confirm-hint" checked={data.chat_confirm} onchange={(e) => void toggle(e.currentTarget, (chat_confirm) => hub.set({ chat_confirm }), () => hub.data?.chat_confirm)} />
          {t('hub_chat_confirm')}
        </label>
        <p class="line muted" id="hub-chat-confirm-hint">{t('hub_chat_confirm_hint')}</p>
      </div>
    </div>

    <div role="tabpanel" id="hub-panel-role" aria-labelledby="hub-tab-role" hidden={section !== 'role'}>
    <h2 id="hub-role-title">{t('hub_role')}</h2>
    <div role="status">
      {#if wish}
        <div class="box ask-back foreign" id="hub-request">
          <h3>{t('hub_request_title')}</h3>
          <p>
            <Words text="hub_request_text" values={{ from: holder || t('hub_nobody'), to: wish.to, by: wish.by, t: formatTs(wish.since) }} />
          </p>
          <div class="actions">
            <button type="button" class="btn main" onclick={() => void answerRequest(wish.to)}>{t('hub_request_yes')}</button>
            <button type="button" class="btn" onclick={() => void answerRequest(null)}>{t('hub_request_no')}</button>
          </div>
        </div>
      {/if}
    </div>
    <form class="actions" id="hub-role" aria-labelledby="hub-role-title" onsubmit={(e) => void giveRole(e)}>
      <div class="field">
        <label for="hub-role-pick">{t('hub_role_label')}</label>
        <select id="hub-role-pick" name="participant" value={choice} onchange={(e) => (picked = e.currentTarget.value)}>
          <option value="">{t('hub_nobody')}</option>
          {#each data.participants as one (one.id)}<option value={one.id} translate="no">{one.id}</option>{/each}
        </select>
      </div>
      <button class="btn" disabled={choice === holder || choice === data.handover?.to}>{t(canHandOver && choice !== holder ? 'hub_handover' : 'hub_role_give')}</button>
      {#if canHandOver && choice !== holder}
        <button type="button" class="btn" onclick={() => void assignNow()}>{t('hub_role_now')}</button>
      {/if}
    </form>
    {#if canHandOver && choice !== holder}<p class="line muted">{t('hub_handover_hint')}</p>{/if}
    {#if data.handover}
      <div class="box" id="hub-handover">
        <p class="foreign">
          <Words text="hub_handover_waits" values={{ to: data.handover.to, t: formatTs(data.handover.since), from: holder }} />
        </p>
        <button type="button" class="btn" onclick={() => void cancelHandover()}>{t('hub_handover_cancel')}</button>
      </div>
    {/if}
    {#if !holder && data.waiting_for_orchestrator}
      <p class="line tone-warn">{t('hub_role_waiting', { n: formatInt(data.waiting_for_orchestrator) })}</p>
    {/if}
    </div>

    <div role="tabpanel" id="hub-panel-participants" aria-labelledby="hub-tab-participants" hidden={section !== 'participants'}>
    <h2>{t('hub_participants')}</h2>
    <ul id="hub-participants">
      {#each data.participants as one (one.id)}
        <li class="box foreign" data-id={one.id}>
          <div class="head">
            <h3 translate="no">{one.name}</h3>
            {#if one.id === holder}<strong>{t('hub_holds')}</strong>{/if}
          </div>
          <p class="small muted">
            <span translate="no">{[one.id, one.provider, one.account].filter(Boolean).join(' · ')}</span> ·
            {one.last_seen ? t('hub_seen', { t: formatTs(one.last_seen) }) : t('hub_never')} ·
            {#if one.wakeable}{t('hub_wakeable')} ·{/if}
            {t('hub_waiting', { n: formatInt(waitingFor(one, data.orchestrator, data.waiting_for_orchestrator)) })}
          </p>
          <label class="check">
            <input
              type="checkbox"
              checked={one.private_ok}
              onchange={(e) =>
                void toggle(
                  e.currentTarget,
                  (private_ok) => hub.allow(one.id, { private_ok }),
                  () => hub.data?.participants.find((p) => p.id === one.id)?.private_ok,
                )}
            />
            {t('hub_private_ok')}
          </label>
          {#if data.remote.open || one.remote_ok}
            <label class="check">
              <input
                type="checkbox"
                checked={one.remote_ok}
                onchange={(e) =>
                  void toggle(
                    e.currentTarget,
                    (remote_ok) => hub.allow(one.id, { remote_ok }),
                    () => hub.data?.participants.find((p) => p.id === one.id)?.remote_ok,
                  )}
              />
              {t('hub_remote_ok')}
            </label>
          {/if}
          <div class="actions">
            <button type="button" class="btn" onclick={() => ask('renew', one.id)}>{t('hub_renew')} <span class="sr-only">{one.id}</span></button>
            <button type="button" class="btn" onclick={() => ask('remove', one.id)}>{t('hub_remove')} <span class="sr-only">{one.id}</span></button>
          </div>
        </li>
      {:else}
        <li class="muted">{t('hub_no_participants')}</li>
      {/each}
    </ul>

    <h2 id="hub-add-title">{t('hub_add_title')}</h2>
    <form class="box add" id="hub-add" aria-labelledby="hub-add-title" onsubmit={(e) => void add(e)}>
      <label class="field">
        {t('hub_id')}
        <input
          name="id"
          required
          maxlength="40"
          pattern="[a-z0-9]+(-[a-z0-9]+)*"
          autocomplete="off"
          autocapitalize="none"
          spellcheck="false"
          aria-describedby="hub-id-hint"
          bind:value={form.id}
        />
      </label>
      <p class="small muted" id="hub-id-hint">{t('hub_id_hint')}</p>
      <label class="field">
        {t('provider')}
        <select name="provider" bind:value={form.provider}>
          {#each PROVIDERS as provider (provider)}<option value={provider}>{word('hub_p_', provider)}</option>{/each}
        </select>
      </label>
      <label class="field">{t('hub_name')} <input name="name" maxlength="80" autocomplete="off" bind:value={form.name} /></label>
      <label class="field">{t('hub_account')} <input name="account" maxlength="80" autocomplete="off" bind:value={form.account} /></label>
      <label class="check"><input type="checkbox" name="private_ok" bind:checked={form.private_ok} /> {t('hub_private_ok')}</label>
      {#if data.remote.open}
        <label class="check"><input type="checkbox" name="remote_ok" bind:checked={form.remote_ok} /> {t('hub_remote_ok')}</label>
      {/if}
      <div class="actions"><button class="btn main" disabled={busy}>{t('hub_add')}</button></div>
    </form>

    <DoorForm door={data.remote} enabled={data.enabled} />
    {#if hub.archive}<ArchiveForm archive={hub.archive} />{/if}

    <h2>{t('hub_messages')}</h2>
    <ul id="hub-messages">
      {#each hub.messages as message (message.seq)}
        <li class="box foreign">
          <p class="small muted">
            <span class="tnum">{formatTs(message.created)}</span> ·
            <span translate="no">{message.from}</span> → <span translate="no">{message.to}</span> ·
            {word('hub_k_', message.kind)} · {t(message.private ? 'is_private' : 'hub_public')} ·
            <span class={message.read ? '' : 'tone-warn'}>{t(message.read ? 'hub_read' : message.waiting ? 'hub_unread' : 'hub_lost')}</span>
          </p>
          {#if message.text === null}
            <p class="muted">{t('hub_no_text')}</p>
          {:else}
            <div class="text">{message.text}</div>
          {/if}
        </li>
      {:else}
        <li class="muted">{t('hub_no_messages')}</li>
      {/each}
    </ul>
    </div>
  {:else if !hub.status.text}
    <p class="line muted">{t('loading')}</p>
  {/if}

  <dialog aria-labelledby="hub-dialog-title" bind:this={dialog} onclose={() => void answered()}>
    <h2 id="hub-dialog-title">{t(asked.what === 'renew' ? 'hub_renew_title' : 'hub_remove_title')}</h2>
    <p class="foreign"><Words text={asked.what === 'renew' ? 'hub_renew_text' : 'hub_remove_text'} values={{ id: asked.id }} /></p>
    <form method="dialog" class="actions">
      <!-- svelte-ignore a11y_autofocus (the answer that changes nothing) -->
      <button class="btn" value="" autofocus>{t('hub_cancel')}</button>
      <button class="btn danger" value="yes">{t(asked.what === 'renew' ? 'hub_renew' : 'hub_remove')}</button>
    </form>
  </dialog>
</div>

<style>
  ul {
    display: grid;
    grid-template-columns: minmax(0, 1fr);
    gap: 0.5rem;
    margin: 0;
    padding: 0;
    list-style: none;
  }
  h3 {
    flex: 1 1 8rem;
    margin: 0;
    color: var(--text);
    font-size: 1rem;
    letter-spacing: normal;
    overflow-wrap: anywhere;
    text-transform: none; /* a name stands as it was written */
  }
  .actions,
  .box .after {
    margin-block-start: 0.5rem;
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
  .add {
    display: grid;
    grid-template-columns: minmax(0, 1fr);
    gap: 0.75rem;
  }
  #hub-id-hint {
    margin-block: -0.5rem 0;
  }
  .new {
    border-color: var(--accent);
  }
  code,
  pre {
    display: block;
    margin: 0 0 0.5rem;
    overflow-wrap: anywhere;
    white-space: pre-wrap;
  }
  .text {
    white-space: pre-wrap;
  }
</style>
