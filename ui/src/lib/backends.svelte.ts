// The backends: ready (has a key; Ollama always), without a key, or with an error in its model list (a rejected key looks
// like a working one otherwise). The errors come from /health (the last listing, no request to a provider) and from GET
// /models once a model field asked for it.
import { t } from './i18n.ts';

const NAMES = { ollama: 'Ollama', openai: 'OpenAI', anthropic: 'Anthropic', gemini: 'Gemini' } as const;
type Id = keyof typeof NAMES;

export interface Backend {
  id: string;
  name: string;
  state: 'ok' | 'none' | 'warn';
  text: string;
}

/** What to do about a rejected key, else the server's own text (it has replaced keys by "<key>"). */
function reason(id: string, message: string): string {
  if (/HTTP 40[13]\b/.test(message)) return t('key_rejected');
  return message.startsWith(`${id}: `) ? message.slice(id.length + 2) : message;
}

class Backends {
  #known = $state.raw<Record<string, boolean> | null>(null);
  #errors = $state.raw<Record<string, string>>({});
  /** GET /models answered: its errors are newer than what /health read from the cache. */
  #fromList = false;
  unreachable = $state(false);
  /** The suggestions of the model fields. */
  presets = $state.raw<readonly string[]>([]);
  /** Backends whose list holds only the built-in suggestions, one text each. */
  incomplete = $state.raw<readonly string[]>([]);
  #asked = false;

  readonly list: readonly Backend[] | null = $derived.by(() => {
    const known = this.#known;
    if (!known) return null;
    return (Object.keys(NAMES) as Id[]).map((id): Backend => {
      const error = this.#errors[id];
      if (!known[id]) return { id, name: NAMES[id], state: 'none', text: t('backend_none') };
      if (typeof error === 'string') return { id, name: NAMES[id], state: 'warn', text: reason(id, error) };
      return { id, name: NAMES[id], state: 'ok', text: t('backend_ok') };
    });
  });

  async load(): Promise<void> {
    try {
      const data = (await (await fetch('/health')).json()) as {
        backends?: Record<string, boolean>;
        catalog_errors?: Record<string, string>;
      };
      this.#known = data.backends ?? {};
      if (!this.#fromList) this.#errors = data.catalog_errors ?? {};
      this.unreachable = false;
    } catch {
      this.unreachable = true;
    }
  }

  /** Asked for on the first focus of a model field: opening the page does not make the server list the providers. */
  async fillPresets(): Promise<void> {
    if (this.#asked) return;
    this.#asked = true;
    try {
      const res = await fetch('/models');
      if (!res.ok) return;
      const data = (await res.json()) as { models?: { id: string }[]; errors?: Record<string, string> };
      const errors = data.errors ?? {};
      this.presets = (data.models ?? []).map((model) => model.id);
      this.#errors = errors;
      this.#fromList = true;
      this.incomplete = Object.keys(errors).map((id) => `${NAMES[id as Id] ?? id}: ${reason(id, errors[id] ?? '')}`);
    } catch {
      // the field works without suggestions
    }
  }
}
export const backends = new Backends();
