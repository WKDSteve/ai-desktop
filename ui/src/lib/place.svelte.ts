/** What is opened from the list of the work. */
export type ThingKind = 'job' | 'entry' | 'branch';

// Where the page is, kept in the part of the address after the #. `#job=<id>` is the address the apps of the family
// open (docs/JOBS.md).
export type Place =
  | { area: 'work'; kind: 'ask' }
  | { area: 'work'; kind: ThingKind; id: string }
  | { area: 'usage'; kind: 'overview' | 'events' }
  | { area: 'hub'; kind: 'hub' | 'accounts' }
  | { area: 'system'; kind: 'system' };

const JOB_ID = /^[0-9a-f]{16}$/;
export const isJobId = (id: string): boolean => JOB_ID.test(id);
/** The entry that is not saved yet. */
export const NEW_ENTRY = 'new';

const ASK: Place = { area: 'work', kind: 'ask' };

export function parsePlace(hash: string): Place {
  const params = new URLSearchParams(hash.replace(/^#/, ''));
  const job = params.get('job');
  if (job !== null && isJobId(job)) return { area: 'work', kind: 'job', id: job };
  for (const kind of ['entry', 'branch'] as const) {
    const id = params.get(kind);
    if (id) return { area: 'work', kind, id };
  }
  const view = params.get('view');
  if (view === 'usage') return { area: 'usage', kind: 'overview' };
  if (view === 'events') return { area: 'usage', kind: 'events' };
  if (view === 'hub') return { area: 'hub', kind: 'hub' };
  if (view === 'accounts') return { area: 'hub', kind: 'accounts' };
  if (view === 'system') return { area: 'system', kind: 'system' };
  return ASK;
}

export function hrefOf(place: Place): string {
  if ('id' in place) return `#${place.kind}=${encodeURIComponent(place.id)}`;
  return { ask: '#view=ask', overview: '#view=usage', events: '#view=events', hub: '#view=hub', accounts: '#view=accounts', system: '#view=system' }[place.kind];
}

/** The id of its tab. */
export const tabOf = (place: Place): string => ('id' in place ? `${place.kind}-${place.id}` : place.kind);

class Router {
  place = $state.raw<Place>(parsePlace(typeof location === 'undefined' ? '' : location.hash));
  /** How often something was opened, also what is open already: the frame closes its drawer then (App.svelte). */
  opened = $state(0);

  go(place: Place, how: 'push' | 'replace' = 'push'): void {
    const href = hrefOf(place);
    if (href !== location.hash) history[how === 'push' ? 'pushState' : 'replaceState'](null, '', href);
    this.place = place;
    this.opened++;
  }
  /** Back, Forward, or an address typed or opened into this tab. */
  read(): void {
    this.place = parsePlace(location.hash);
    this.opened++;
  }
}
export const router = new Router();
