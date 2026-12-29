<script lang="ts">
  // One line of the list of the work: a link, so that it opens in a tab of its own as well.
  import { shellOf } from 'appkit-ui/shell';
  import Dot from './Dot.svelte';
  import { formatInt, shortTs } from './format.ts';
  import { t, word } from './i18n.ts';
  import { hrefOf, router, tabOf } from './place.svelte.ts';
  import { placeOf, type Item } from './work.ts';

  let { item }: { item: Item } = $props();
  const shell = shellOf();
  const place = $derived(placeOf(item));
  const current = $derived(tabOf(router.place) === tabOf(place));

  type Tone = 'muted' | 'ok' | 'warn' | 'bad' | 'busy';
  const shown = $derived.by((): { title: string; tone: Tone; time: string; what: string; name: string; more: string } => {
    if (item.kind === 'job') {
      const { job } = item;
      const waits = job.status !== 'running' && job.image?.state === 'ready';
      const tone: Tone =
        job.status === 'running' ? 'busy' : waits || job.status === 'prefilled' || job.status === 'needs_confirmation' ? 'warn' : job.status === 'done' ? 'ok' : job.status === 'failed' ? 'bad' : 'muted';
      return { title: job.title, tone, time: shortTs(job.created), what: t('job'), name: job.source, more: waits ? t('image_waits') : word('status_', job.status) };
    }
    if (item.kind === 'entry') {
      const { entry } = item;
      const more = entry.running || entry.waiting ? t('status_running') : entry.paused ? t('s_paused') : entry.next || t('s_off');
      return {
        title: entry.name,
        tone: entry.running || entry.waiting ? 'busy' : entry.paused || entry.missed ? 'warn' : 'muted',
        time: '',
        what: t('o_schedule'),
        name: '',
        more: entry.missed ? `${more} · ${t('s_missed')}${entry.missed}` : more,
      };
    }
    const { branch } = item;
    return {
      title: branch.subject,
      tone: 'warn',
      time: shortTs(branch.when),
      what: t('kind_branch'),
      name: branch.name,
      more: branch.unpushed ? t('branch_unpushed', { n: formatInt(branch.unpushed) }) : t('branch_pushed'),
    };
  });

  function choose(e: MouseEvent): void {
    if (e.ctrlKey || e.metaKey || e.shiftKey || e.altKey) return;
    e.preventDefault();
    router.go(place);
    if (shell && shell.width !== 'wide') shell.set('side', false); // the drawer lies over what was chosen
  }
</script>

<li>
  <a href={hrefOf(place)} aria-current={current ? 'true' : undefined} data-kind={item.kind} data-id={item.id} onclick={choose}>
    <span class="mark"><Dot tone={shown.tone} /></span>
    <span class="title">{shown.title}</span>
    <span class="time tnum">{shown.time}</span>
    <span class="sub">{shown.what}{#if shown.name}{' · '}<span translate="no">{shown.name}</span>{/if} · {shown.more}</span>
  </a>
</li>

<style>
  a {
    display: grid;
    grid-template-columns: auto minmax(0, 1fr) auto;
    gap: 0.1rem 0.5rem;
    padding: 0.4rem 0.75rem;
    color: var(--text);
    text-decoration: none;
  }
  a:hover {
    background: var(--surface-2);
  }
  a:focus-visible {
    outline-offset: -2px;
  }
  /* Not by the colour alone: the bar at its edge. */
  a[aria-current] {
    background: var(--accent-soft);
    box-shadow: inset 3px 0 0 var(--accent);
  }
  .mark {
    display: grid;
    align-content: center;
  }
  .title {
    overflow: hidden;
    font-weight: 600;
    text-overflow: ellipsis;
    white-space: nowrap;
  }
  .time {
    color: var(--muted);
    font-size: 0.85rem;
  }
  .sub {
    grid-column: 2 / -1;
    color: var(--muted);
    font-size: 0.85rem;
    overflow-wrap: anywhere;
  }
  a[aria-current] :is(.sub, .time) {
    color: var(--text);
  }
  @media (pointer: coarse) {
    a {
      min-block-size: 44px;
    }
  }
</style>
