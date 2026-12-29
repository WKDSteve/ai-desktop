// Scheduled runs (docs/SCHEDULE.md). Prompts and answers are foreign text.
import { t } from './i18n.ts';
import { note, type Note } from './note.ts';
import { NEW_ENTRY } from './place.svelte.ts';
import { call, errorText } from './session.svelte.ts';

export interface Run {
  when: string;
  state: string;
  model: string;
  duration_ms: number;
  input_tokens: number;
  output_tokens: number;
  usd: number | null;
  error?: string;
  text: string;
}
export interface Entry {
  id: string;
  name: string;
  prompt: string;
  source: string;
  model: string;
  kind: 'daily' | 'every';
  at: string;
  minutes: number;
  enabled: boolean;
  month_runs: number;
  month_unknown: number;
  month_usd: number | null;
  paused: boolean;
  missed: string;
  next: string;
  running: boolean;
  waiting: boolean;
  runs: Run[];
}
interface Answer extends Partial<Entry> {
  status?: string;
  enabled?: boolean;
  entries?: Entry[];
}

export const isActive = (entry: Entry): boolean => entry.running || entry.waiting;

/** The fields of an entry as the person sees them. Kept while the page is open, saved or not. */
export class EntryForm {
  name = $state('');
  prompt = $state('');
  source = $state(false);
  model = $state('');
  at = $state('07:30');
  minutes = $state<number | null>(null);
  enabled = $state(false);

  constructor(entry?: Entry) {
    if (!entry) return;
    this.name = entry.name;
    this.prompt = entry.prompt;
    this.source = entry.source !== 'none';
    this.model = entry.model;
    this.at = entry.at;
    this.minutes = entry.kind === 'every' ? entry.minutes : null;
    this.enabled = entry.enabled;
  }
  get body() {
    const { name, prompt, model, at, minutes, enabled } = this;
    return {
      name, prompt, model, at, enabled,
      source: this.source ? 'open_tasks' : 'none',
      ...(minutes ? { kind: 'every', minutes } : { kind: 'daily' }),
    };
  }
}

class Schedule {
  enabled = $state(false);
  entries = $state.raw<readonly Entry[]>([]);
  loaded = $state(false);
  /** The entry on the page, with the texts of its runs. */
  shown = $state.raw<Entry | null>(null);
  #shownId = '';
  forms = $state<Record<string, EntryForm>>({});
  status = $state.raw<{ id: string; note: Note } | null>(null);
  /** One read after the other: an older answer never comes last. */
  #reads: Promise<void> = Promise.resolve();

  /** An entry is on the page. Returns what ends that. */
  show(id: string): () => void {
    this.#shownId = id;
    if (this.shown?.id !== id) this.shown = null;
    if (id === NEW_ENTRY) this.forms[id] ??= new EntryForm();
    else void this.load();
    return () => {
      if (this.#shownId === id) this.#shownId = '';
    };
  }

  load(): Promise<void> {
    const read = () => this.#read();
    return (this.#reads = this.#reads.then(read, read));
  }
  async #read(): Promise<void> {
    const id = this.#shownId;
    const [all, shown] = await Promise.all([
      call<Answer>('GET', '/schedule').catch(() => null),
      id && id !== NEW_ENTRY ? call<Entry>('GET', '/schedule/' + id).catch(() => null) : null,
    ]);
    if (!all) return;
    this.enabled = all.enabled === true;
    this.entries = all.entries ?? [];
    this.loaded = true;
    if (id !== this.#shownId) return; // another one was picked meanwhile
    this.shown = shown;
    if (shown) this.forms[id] ??= new EntryForm(shown);
  }

  /** Resolves to nothing when the person says no to a model that is not local, or when it failed. */
  async #change(id: string, method: string, path: string, body?: object): Promise<Answer | null> {
    this.status = null;
    let done: Answer | null = null;
    try {
      done = await call<Answer>(method, '/schedule' + path, body);
      if (done.status === 'needs_confirmation') {
        done = confirm(t('s_cloud', { model: done.model ?? '' }))
          ? await call<Answer>(method, '/schedule' + path, { ...body, confirm_cloud: true })
          : null;
      }
    } catch (err) {
      this.status = { id, note: note(t('error') + errorText(err), 'bad') };
      done = null;
    }
    await this.load();
    return done;
  }

  switchAll(enabled: boolean): Promise<Answer | null> {
    this.enabled = enabled;
    return this.#change('', 'PUT', '', { enabled });
  }
  /** Resolves to the id of the saved entry. */
  async save(id: string): Promise<string | null> {
    const form = this.forms[id];
    if (!form) return null;
    const isNew = id === NEW_ENTRY;
    const done = await this.#change(id, isNew ? 'POST' : 'PUT', isNew ? '' : '/' + id, form.body);
    if (!done?.id) return null;
    this.forms[done.id] = new EntryForm(done as Entry);
    if (isNew) this.forms[NEW_ENTRY] = new EntryForm();
    return done.id;
  }
  async runOrStop(entry: Entry): Promise<void> {
    await this.#change(entry.id, 'POST', `/${entry.id}/${isActive(entry) ? 'cancel' : 'run'}`);
  }
  async drop(entry: Entry): Promise<boolean> {
    if (!confirm(`${t('branch_discard')}: ${entry.name}?`)) return false;
    if (!(await this.#change(entry.id, 'DELETE', '/' + entry.id))) return false;
    delete this.forms[entry.id];
    return true;
  }
}
export const schedule = new Schedule();
