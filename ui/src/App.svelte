<script lang="ts">
  // The frame of the page (appkit-ui, `shell`): rail, side bar, tabs, content, facts, status bar. What is open stands in
  // the address (place.svelte.ts); every state lives in lib/, so a view that is left loses nothing.
  import Shell from 'appkit-ui/Shell.svelte';
  import { PinnedTabs, ShellState, tabPanel, type RailItem, type StatusField, type Tab } from 'appkit-ui/shell';
  import StatusBar from 'appkit-ui/StatusBar.svelte';
  import TabStrip from 'appkit-ui/TabStrip.svelte';
  import Brand from 'appkit-ui/Brand.svelte';
  import MenuBar, { type Menu, type MenuItem } from 'appkit-ui/MenuBar.svelte';
  import { tick, untrack } from 'svelte';
  import { ask } from './lib/ask.svelte.ts';
  import { backends } from './lib/backends.svelte.ts';
  import { branches, branchId } from './lib/branches.svelte.ts';
  import Dot from './lib/Dot.svelte';
  import { events } from './lib/events.svelte.ts';
  import { formatCost, formatInt } from './lib/format.ts';
  import { hub } from './lib/hub.svelte.ts';
  import { shellText, t, type Key } from './lib/i18n.ts';
  import { jobs, type Job } from './lib/jobs.svelte.ts';
  import { hrefOf, NEW_ENTRY, parsePlace, router, tabOf, type Place, type ThingKind } from './lib/place.svelte.ts';
  import { modelRule } from './lib/rule.svelte.ts';
  import { schedule } from './lib/schedule.svelte.ts';
  import { session } from './lib/session.svelte.ts';
  import { settings } from './lib/settings.svelte.ts';
  import { store } from './lib/store.ts';
  import { usage } from './lib/usage.svelte.ts';
  import type AskView from './views/AskView.svelte';
  import HubArea from './views/HubArea.svelte';
  import Options from './views/Options.svelte';
  import SystemArea from './views/SystemArea.svelte';
  import UsageArea from './views/UsageArea.svelte';
  import WorkArea from './views/WorkArea.svelte';

  let { icon }: { icon: string } = $props();

  const shell = new ShellState('ai-desktop.shell', store);
  const pinned = new PinnedTabs('ai-desktop.tabs', store);
  const place = $derived(router.place);
  let options = $state<string | null>(null);
  let askView: AskView | undefined = $state();

  const ASK: Place = { area: 'work', kind: 'ask' };
  const placeOfTab = (tab: Tab): Place => parsePlace(tab.href);

  // ── what is open ───────────────────────────────────────────────────────────────────────────────────────────────

  const jobOf = (id: string): Job | null => jobs.list.find((job) => job.id === id) ?? null;
  function nameOf(at: Place): string {
    if (at.area === 'usage') return t(at.kind === 'events' ? 'events' : 'overview');
    if (at.area === 'hub') return t(at.kind === 'accounts' ? 'hub_accounts' : 'hub');
    if (at.area === 'system') return t('system');
    if (at.kind === 'ask') return t('new_question');
    if (at.kind === 'job') return (jobOf(at.id) ?? jobs.open(at.id).data)?.title ?? t('job');
    if (at.kind === 'entry') return at.id === NEW_ENTRY ? t('s_new') : (schedule.entries.find((e) => e.id === at.id)?.name ?? t('o_schedule'));
    const branch = branches.list.find((one) => branchId(one) === at.id);
    return branch ? `${t('kind_branch')}: ${branch.name}` : t('kind_branch');
  }
  function isGone(at: Place): boolean {
    if (!('id' in at) || at.id === NEW_ENTRY) return false;
    // One with text nobody saved stays: that text is nowhere else.
    if (at.kind === 'job' && jobs.open(at.id).edited) return false;
    if (at.kind === 'job') return jobs.open(at.id).missing || (jobs.loaded && jobOf(at.id) === null && jobs.open(at.id).data === null);
    if (at.kind === 'entry') return schedule.loaded && !schedule.entries.some((e) => e.id === at.id);
    return branches.loaded && branches.status?.id !== at.id && !branches.list.some((one) => branchId(one) === at.id);
  }
  /** The tab of what is open, while it is not pinned: one place that the next thing takes over. */
  const passing: Tab | null = $derived(
    'id' in place && !pinned.has(tabOf(place)) ? { id: tabOf(place), label: nameOf(place), href: hrefOf(place) } : null,
  );
  /** What is kept in the browser of a pinned tab: never the title of a job of a private area. */
  const offer: Tab | null = $derived.by(() => {
    if (!passing || !('id' in place) || place.id === NEW_ENTRY || isGone(place)) return null;
    const secret = place.kind === 'job' && (jobOf(place.id) ?? jobs.open(place.id).data)?.private !== false;
    return secret ? { ...passing, label: t('private_job') } : passing;
  });
  const strip: readonly Tab[] = $derived.by(() => {
    const tab = (at: Place): Tab => ({ id: tabOf(at), label: nameOf(at), href: hrefOf(at) });
    if (place.area === 'usage') return [tab({ area: 'usage', kind: 'overview' }), tab({ area: 'usage', kind: 'events' })];
    if (place.area === 'hub') return [tab({ area: 'hub', kind: 'hub' }), tab({ area: 'hub', kind: 'accounts' })];
    if (place.area === 'system') return [tab({ area: 'system', kind: 'system' })];
    return [tab(ASK), ...(passing ? [passing] : [])];
  });
  const goneTab = (id: string): boolean => {
    const tab = pinned.list.find((one) => one.id === id);
    return tab !== undefined && isGone(placeOfTab(tab));
  };
  function close(kind: ThingKind, id: string): void {
    const tab = tabOf({ area: 'work', kind, id });
    pinned.unpin(tab);
    if (tabOf(router.place) === tab) router.go(ASK, 'replace');
  }

  // A drawer lies over the content, which cannot be used meanwhile: whatever is opened, and from wherever (a row, a link
  // in the facts, Back, a job that came in), closes it. The kit does so for another area only.
  $effect(() => {
    if (router.opened === 0) return;
    untrack(() => {
      if (shell.drawer !== null) shell.set(shell.drawer, false);
    });
  });

  async function newQuestion(): Promise<void> {
    router.go(ASK);
    await tick();
    askView?.focus();
  }
  /** The area was left with something open: back to that. */
  let lastWork = $state.raw<Place>(ASK);
  $effect(() => {
    if (place.area === 'work') lastWork = place;
  });

  const rail: RailItem[] = $derived([
    { id: 'work', label: t('work'), icon: workIcon, at: place.area === 'work' ? place : lastWork },
    { id: 'usage', label: t('usage'), icon: usageIcon, at: { area: 'usage', kind: 'overview' } as Place },
    { id: 'hub', label: t('hub'), icon: hubIcon, at: { area: 'hub', kind: 'hub' } as Place },
    { id: 'system', label: t('system'), icon: systemIcon, at: { area: 'system', kind: 'system' } as Place },
  ].map(({ at, ...item }) => ({ ...item, href: hrefOf(at), current: place.area === item.id, onselect: () => router.go(at) })));

  // The menu bar (appkit `MenuBar`): every view reachable as a link, and the keyboard help. The rail, the "+ question"
  // button and Options stay as they are; this adds reach, it takes nothing away.
  const menus: Menu[] = $derived(
    [
      {
        id: 'view',
        label: t('menu_view'),
        items: [
          { id: 'work', at: lastWork },
          { id: 'usage', at: { area: 'usage', kind: 'overview' } as Place },
          { id: 'hub', at: { area: 'hub', kind: 'hub' } as Place },
          { id: 'accounts', at: { area: 'hub', kind: 'accounts' } as Place },
          { id: 'system', at: { area: 'system', kind: 'system' } as Place },
        ].map(
          ({ id, at }): MenuItem => ({ kind: 'action', id, label: t(id as Key), href: hrefOf(at), onselect: () => router.go(at) }),
        ),
      },
      {
        id: 'help',
        label: t('menu_help'),
        items: (['help_f6', 'help_tabs', 'help_escape'] as const).map((id): MenuItem => ({ kind: 'info', id, label: t(id) })),
      },
    ].map((menu) => ({ ...menu, mnemonic: menu.label.slice(0, 1) })),
  );

  // ── what the server says ───────────────────────────────────────────────────────────────────────────────────────

  /** A job that came in while the person was busy with something else. */
  let arrived = $state('');
  /** In a field, or waiting for an answer: a new job is said then, not shown over it. */
  const isBusy = (): boolean =>
    ask.busy || (document.hasFocus() && document.activeElement?.matches('input, textarea, select, dialog *') === true);

  async function jobChanged(id: string): Promise<void> {
    void branches.load();
    const job = await jobs.changed(id);
    void usage.changed();
    if (job) arrive(job);
  }
  function arrive({ id, title }: Job): void {
    if (place.kind === 'job' && place.id === id) return;
    if (isBusy()) arrived = t('job_arrived', { title });
    else router.go({ area: 'work', kind: 'job', id });
  }
  /** What happened while nobody told this page: before it was connected, or between two connections. */
  async function catchUp(): Promise<void> {
    void branches.load();
    void schedule.load();
    hub.changed();
    if (session.tookOver()) {
      // Refused while this tab was logged out. None of them writes over what the person typed.
      void settings.load();
      void modelRule.load();
      void usage.loadToday();
      void usage.changed();
    }
    const job = await jobs.catchUp();
    if (job) arrive(job);
  }
  untrack(() => {
    void backends.load();
    void branches.load();
    void schedule.load();
    void settings.load();
    void modelRule.load();
    void usage.loadToday();
    void jobs.start();
    void events.follow(() => void catchUp(), (event) => {
      if (event.type === 'job') void jobChanged(String(event.message));
      if (event.type === 'schedule') void schedule.load();
      if (event.type === 'hub') hub.changed();
    });
  });

  const failing = $derived(backends.list?.filter((one) => one.state === 'warn') ?? []);
  const fields: StatusField[] = $derived([
    {
      id: 'connection',
      label: t('connection'),
      text: t(events.state),
      tone: events.state === 'connected' ? 'ok' : events.state === 'connecting' ? 'busy' : 'error',
      say: events.state === 'disconnected' ? t('disconnected') : '',
    },
    {
      id: 'backends',
      label: t('backends'),
      text: backends.unreachable
        ? t('unreachable')
        : backends.list
          ? `${t('backends')}: ` + [t('backends_ready', { n: backends.list.filter((one) => one.state === 'ok').length }), failing.length && t('backends_failed', { n: failing.length })]
              .filter(Boolean)
              .join(', ')
          : t('loading'),
      tone: backends.unreachable ? 'error' : failing.length ? 'warn' : backends.list ? 'ok' : 'busy',
      popover: backendList,
    },
    { id: 'jobs', label: t('running_label'), text: t('running_count', { n: jobs.running }), ...(jobs.running ? { tone: 'busy' as const } : {}), say: arrived },
    {
      id: 'models',
      label: t('rule_title'),
      text: `${t('rule_title')}: ${modelRule.short || t('loading')}`,
      ...(modelRule.unreadable ? { tone: 'warn' as const } : {}),
      onselect: () => (options = 'models'),
    },
    {
      id: 'cost',
      label: t('cost_today'),
      text: `${t('cost_today')}: ` + (usage.today ? `${formatCost(usage.today.requests ? usage.today.cost_usd : 0)} USD` : '—'),
      onselect: () => router.go({ area: 'usage', kind: 'overview' }),
      refresh: { every: 300_000, ask: () => usage.loadToday() },
    },
    { id: 'help', label: t('help'), text: t('help'), popover: help, end: true },
  ]);
</script>

<!-- Back, Forward, an address opened into this tab; a ticket in it is a login. -->
<svelte:window
  onhashchange={() => {
    session.ticketArrived();
    router.read();
    if (router.place.kind === 'job') void jobs.load();
  }}
  onpopstate={() => router.read()}
/>
<svelte:document
  onvisibilitychange={() => {
    if (!document.hidden) void modelRule.load();
  }}
/>

{#snippet workIcon()}
  <svg width="18" height="18" viewBox="0 0 18 18" fill="none" stroke="currentColor" stroke-width="1.5"><path d="M3 5h12M3 9h12M3 13h7" /></svg>
{/snippet}
{#snippet usageIcon()}
  <svg width="18" height="18" viewBox="0 0 18 18" fill="none" stroke="currentColor" stroke-width="1.5"><path d="M4 15V9m5 6V3m5 12V7" /></svg>
{/snippet}
{#snippet hubIcon()}
  <svg width="18" height="18" viewBox="0 0 18 18" fill="none" stroke="currentColor" stroke-width="1.4"
    ><circle cx="9" cy="9" r="2.2" /><circle cx="3.5" cy="4" r="1.5" /><circle cx="14.5" cy="4" r="1.5" /><circle cx="9" cy="15.3" r="1.5" /><path
      d="M4.6 5 7.3 7.5M13.4 5l-2.7 2.5M9 11.2v2.6"
    /></svg
  >
{/snippet}
{#snippet systemIcon()}
  <svg width="18" height="18" viewBox="0 0 18 18" fill="none" stroke="currentColor" stroke-width="1.4"
    ><rect x="2.5" y="3.5" width="13" height="8.5" rx="1.2" /><path d="M6 15h6" /></svg
  >
{/snippet}
{#snippet optionsIcon()}
  <svg width="18" height="18" viewBox="0 0 18 18" fill="none" stroke="currentColor" stroke-width="1.4"
    ><path d="M2.5 5.5h7m4 0h2M2.5 12.5h2m4 0h7" /><circle cx="11.5" cy="5.5" r="2" /><circle cx="6.5" cy="12.5" r="2" /></svg
  >
{/snippet}

{#snippet backendList()}
  <ul class="backends">
    {#each backends.list ?? [] as backend (backend.id)}
      <li>
        <Dot tone={backend.state === 'none' ? 'muted' : backend.state} />
        <span class="foreign"><strong translate="no">{backend.name}</strong>: {backend.text}</span>
      </li>
    {:else}
      <li>{t(backends.unreachable ? 'unreachable' : 'loading')}</li>
    {/each}
  </ul>
{/snippet}
{#snippet help()}
  <ul class="help">
    <li>{t('help_f6')}</li>
    <li>{t('help_tabs')}</li>
    <li>{t('help_escape')}</li>
  </ul>
{/snippet}

<Shell
  {shell}
  t={shellText}
  {rail}
  railEnd={[{ id: 'options', label: t('options'), icon: optionsIcon, onselect: () => (options = 'models') }]}
>
  {#snippet bar()}
    <div class="bar">
      <Brand label="{t('app_name')} Dashboard" hint={t('app_name')} onclick={() => router.go(lastWork)}>
        <span class="brand-mark"><img src={icon} alt="" width="20" height="20" /></span>
        <!-- The name of the app, for a reader and the page's language; the logo stands for it by sight. The app name
             itself is a name, not a word to translate (`translate="no"`), the word next to it is. -->
        <strong id="app-title" class="sr-only"><span translate="no">{t('app_name')}</span> Dashboard</strong>
      </Brand>
      <MenuBar {menus} label={t('menu_label')} />
      <span class="spacer"></span>
      <button type="button" class="btn main" id="new-question" onclick={() => void newQuestion()}>+ {t('new_question')}</button>
    </div>
  {/snippet}
  {#snippet tabs()}
    {#if place.area === 'work'}
      <TabStrip
        label={t('work_tabs')}
        tabs={strip}
        {pinned}
        current={tabOf(place)}
        panel="view"
        t={shellText}
        gone={goneTab}
        {offer}
        onselect={(tab) => router.go(placeOfTab(tab))}
      />
    {:else}
      <TabStrip
        label={t(place.area === 'usage' ? 'usage_tabs' : place.area === 'hub' ? 'hub_tabs' : 'system_tabs')}
        tabs={strip}
        current={tabOf(place)}
        panel="view"
        t={shellText}
        onselect={(tab) => router.go(placeOfTab(tab))}
      />
    {/if}
  {/snippet}
  {#snippet status()}
    <StatusBar {fields} />
  {/snippet}

  <!-- The server wants a login: the page was opened without a ticket, or the server started anew. -->
  {#if session.needsLogin}
    <div class="notice" id="login-banner" role="alert">
      <h2>{t('login_title')}</h2>
      <p>{t('login_hint')}</p>
    </div>
  {/if}
  <!-- config.json cannot be read, or it was not valid and the defaults took its place. -->
  {#if settings.trouble}
    <div class="notice" id="settings-notice" role="alert">
      <h2>{t('settings_lost')}</h2>
      <p id="settings-notice-text">{t(settings.trouble.state === 'reset' ? 'settings_reset' : 'settings_unreadable', { file: settings.trouble.detail || 'config.json.corrupt-…' })}</p>
      {#if settings.trouble.state === 'reset'}
        <div class="actions">
          <button type="button" class="btn main" onclick={() => (options = 'jobs')}>{t('settings_enter')}</button>
          <button type="button" class="btn" id="settings-confirm" onclick={() => void settings.save('confirm')}>{t('settings_confirm')}</button>
        </div>
      {/if}
    </div>
  {/if}

  <div {...tabPanel('view', tabOf(place))}>
    {#if place.area === 'work'}
      <WorkArea {place} label={nameOf(place)} gone={isGone(place)} onclose={close} bind:askView />
    {:else if place.area === 'usage'}
      <UsageArea events={place.kind === 'events'} />
    {:else if place.area === 'hub'}
      <HubArea accounts={place.kind === 'accounts'} />
    {:else}
      <SystemArea />
    {/if}
  </div>
</Shell>

<Options bind:page={options} onclose={() => (options = null)} />

<!-- The suggestions of every model field. -->
<datalist id="models">
  {#each backends.presets as id (id)}<option value={id}></option>{/each}
</datalist>

<style>
  .bar {
    display: flex;
    align-items: center;
    gap: 0.6rem;
    padding: 0.4rem 0.75rem;
  }
  .spacer {
    flex: 1;
    min-inline-size: 0;
  }
  .brand-mark {
    display: inline-flex;
    vertical-align: middle;
  }
  /* The brand is a tap target (WCAG 2.5.8): the logo alone is only 20 px, so the button keeps at least 24 px each way.
     Centring the logo inside keeps the look the same. */
  :global(.bar .kit-brand) {
    display: inline-flex;
    align-items: center;
    justify-content: center;
    min-inline-size: 1.75rem;
    min-block-size: 1.75rem;
  }
  .notice {
    margin: 0.75rem 1.25rem 0;
    padding: 0.75rem 1rem;
    background: color-mix(in srgb, var(--warn) 8%, var(--surface));
    border: 1px solid var(--warn);
    border-radius: var(--radius);
    overflow-wrap: anywhere;
  }
  .notice h2,
  .notice p {
    margin: 0 0 0.4rem;
  }
  .backends,
  .help {
    display: grid;
    gap: 0.4rem;
    margin: 0;
    padding: 0;
    list-style: none;
  }
  .backends li {
    display: flex;
    align-items: baseline;
    gap: 0.5rem;
  }
</style>
