// Usage: GET /usage. Provider and model names come from foreign requests: text only.
import { latestWins } from 'appkit-ui/visible';
import { isoSeconds } from './format.ts';
import { t } from './i18n.ts';
import { note, type Note } from './note.ts';
import { call, errorText } from './session.svelte.ts';

export interface Group {
  requests?: number;
  ok?: number;
  failed?: number;
  prompt_tokens?: number;
  completion_tokens?: number;
  cost_usd?: number | null;
  unpriced?: number;
}
export interface UsageEvent {
  ts: string;
  provider: string;
  model?: string;
  ok: boolean;
  error_kind?: string;
  stream?: boolean;
  prompt_tokens?: number;
  completion_tokens?: number;
  duration_ms?: number;
  source?: string;
}
interface Answer {
  totals?: Group;
  by_provider?: Record<string, Group>;
  events?: UsageEvent[];
}

const DAY = 24 * 3600e3;
const RANGES = { '24h': DAY, '7d': 7 * DAY, '30d': 30 * DAY, all: 0 } as const;
export type Range = keyof typeof RANGES;

class Usage {
  provider = $state('');
  range = $state<Range>('7d');
  /** Every provider seen since the page was opened: a filter must not take the others out of the choice. */
  providers = $state.raw<readonly string[]>([]);
  data = $state.raw<Answer | null>(null);
  status = $state.raw<Note>(note(''));
  /** What today cost so far, for the status bar; null while it is not known. */
  today = $state.raw<Group | null>(null);
  #newest = latestWins();

  async load(): Promise<void> {
    const current = this.#newest();
    const params = new URLSearchParams();
    if (this.provider) params.set('provider', this.provider);
    const ms = RANGES[this.range];
    if (ms) params.set('since', isoSeconds(new Date(Date.now() - ms)));
    params.set('limit', '50');
    try {
      const data = await call<Answer>('GET', '/usage?' + params);
      if (!current()) return;
      this.data = data;
      this.providers = [...new Set([...this.providers, ...Object.keys(data.by_provider ?? {})])].sort();
      if (this.provider && !this.providers.includes(this.provider)) this.provider = '';
      this.status = note(t('usage_note'));
    } catch (err) {
      if (current()) this.status = note(t('usage_failed') + errorText(err), 'bad');
    }
  }
  async loadToday(): Promise<void> {
    const midnight = new Date();
    midnight.setHours(0, 0, 0, 0);
    const params = new URLSearchParams({ since: isoSeconds(midnight), limit: '1' });
    try {
      this.today = (await call<Answer>('GET', '/usage?' + params)).totals ?? null;
    } catch {
      this.today = null;
    }
  }
  /** A request went out: what is on the page is older than that. */
  async changed(): Promise<void> {
    await Promise.all([this.loadToday(), this.data ? this.load() : undefined]);
  }
}
export const usage = new Usage();
