// The general rule about AI models (docs/MODEL-RULE.md); the server reads the text.
import { formatTs } from './format.ts';
import { t } from './i18n.ts';
import { note, type Note } from './note.ts';
import { call, CallError, errorText, type AgainstRule } from './session.svelte.ts';

type Names = 'off' | 'only' | 'prefer' | 'conflicts';
interface Read {
  rule: { [K in Names]?: string[] } & { unread: { text: string }[]; ask: string[]; unreadable?: boolean };
  set_at?: string;
  error?: string;
}
interface Rule extends Read {
  text: string;
  etag: string;
}

export const againstRule = (rule: AgainstRule): boolean =>
  confirm(t(rule.text ? 'rule_against' : 'rule_gone', { text: rule.text ?? '', model: rule.model ?? '' }));

const familyNames = (names: readonly string[]): string =>
  names.map((name) => ({ gpt: 'GPT', local: t('rule_local') })[name] ?? name.charAt(0).toUpperCase() + name.slice(1)).join(', ');

const partsOf = ({ rule }: Read): string[] =>
  (['off', 'only', 'prefer', 'conflicts'] as const)
    .filter((key) => rule[key]?.length)
    .map((key) => t(`rule_${key}`, { names: familyNames(rule[key] ?? []) }));

class ModelRule {
  text = $state('');
  state = $state.raw<Note>(note(''));
  #kept = $state.raw<Rule | null>(null);
  #timer: ReturnType<typeof setTimeout> | undefined;

  /** What is in force, in a few words, for the status bar. */
  readonly short = $derived.by(() => {
    if (!this.#kept) return '';
    if (this.#kept.rule.unreadable) return t('rule_short_unreadable');
    return partsOf(this.#kept).join(', ') || t('rule_short_none');
  });
  readonly unreadable = $derived(this.#kept?.rule.unreadable === true);

  #show(read: Read, lead: string): void {
    const { rule } = read;
    const parts = partsOf(read);
    if (read.set_at) parts.push(t('rule_since') + formatTs(read.set_at));
    const lines = rule.unread.map((part) => t('rule_unread', part));
    if (rule.ask.length) lines.push(t('rule_asks', { models: familyNames(rule.ask) }));
    if (parts.length) lines.unshift(lead + parts.join(' · ') + '.');
    if (rule.unreadable) lines.push(t('rule_unreadable') + (read.error ?? ''));
    this.state = note(
      lines.join(' ') || t('rule_none'),
      rule.unreadable || rule.unread.length || rule.conflicts?.length ? 'warn' : 'text',
    );
  }
  #failed = (err: unknown): void => {
    this.state = note(t('error') + errorText(err), 'bad');
  };

  /** What is typed and not saved stays in the field. */
  async load(lead = ''): Promise<void> {
    try {
      const before = this.#kept?.text ?? '';
      const kept = await call<Rule>('GET', '/model-rule');
      const typed = this.text !== before;
      this.#kept = kept;
      if (!typed) this.text = kept.text;
      if (!typed || lead) this.#show(kept, lead + t('rule_now'));
    } catch (err) {
      this.#failed(err);
    }
  }

  /** What the text would do, said a moment after the last letter: a screen reader reads the line out. */
  typed(): void {
    clearTimeout(this.#timer);
    this.#timer = setTimeout(async () => {
      const { text } = this;
      try {
        const read = await call<Read>('POST', '/model-rule/preview', { text });
        if (text === this.text) this.#show(read, t('rule_would'));
      } catch (err) {
        this.#failed(err);
      }
    }, 500);
  }

  async save(): Promise<void> {
    clearTimeout(this.#timer);
    const { text } = this;
    try {
      const kept = await call<Rule>('PUT', '/model-rule', { text, etag: this.#kept?.etag ?? '' });
      this.#kept = kept;
      if (text === this.text) this.text = kept.text;
      this.#show(kept, t('rule_now'));
    } catch (err) {
      // Another program was first: the next click writes over it.
      if (err instanceof CallError && err.http === 409) await this.load(t('rule_changed'));
      else this.#failed(err);
    }
  }
}
export const modelRule = new ModelRule();
