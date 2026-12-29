// A question to any model (POST /ask/stream), by hand, without curl or ai.nvim.
import { keep, store } from './store.ts';
import { t } from './i18n.ts';
import { note, type Note } from './note.ts';
import { againstRule } from './rule.svelte.ts';
import { api, errorText, type AgainstRule } from './session.svelte.ts';
import { streamObjects } from './stream.ts';
import { usage } from './usage.svelte.ts';

// A prompt that is not sent survives a reload; never an answer, and never the text of a job, which may come from a
// private area (a reload asks first there: main.ts).
const DRAFT_KEY = 'ai-desktop.draft.ask';

interface Piece {
  delta?: string;
  error?: { message?: string } | string;
  rule?: AgainstRule;
}

class Ask {
  #prompt = $state(store.getItem(DRAFT_KEY) ?? '');
  model = $state('');
  output = $state('');
  status = $state.raw<Note>(note(''));
  /** The reason the prompt was not sent, at its field. */
  error = $state('');
  busy = $state(false);
  #abort: AbortController | null = null;

  get prompt(): string {
    return this.#prompt;
  }
  set prompt(text: string) {
    this.#prompt = text;
    this.error = '';
    keep(DRAFT_KEY, text);
  }

  /** Resolves to false when there is nothing to send. */
  async send(confirmRule = false): Promise<boolean> {
    const prompt = this.#prompt.trim();
    if (!prompt) {
      this.error = t('prompt_required');
      return false;
    }
    const model = this.model.trim();
    this.output = '';
    this.status = note(t('sending'));
    this.busy = true;
    this.#abort = new AbortController();
    let again = false;

    // One write per frame, not per token: each one is a layout.
    let pending = '';
    let frame = 0;
    const flush = (): void => {
      cancelAnimationFrame(frame);
      frame = 0;
      this.output += pending;
      pending = '';
    };

    try {
      const res = await api('/ask/stream', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ prompt, ...(model && { model }), ...(confirmRule && { confirm_rule: true }) }),
        signal: this.#abort.signal,
      });
      if (!res.ok || !res.body) throw new Error('HTTP ' + res.status);
      this.status = note(t('streaming'));
      let failed = false;
      for await (const piece of streamObjects<Piece>(res.body)) {
        if (piece.error) {
          failed = true;
          this.status = note(t('error') + (typeof piece.error === 'string' ? piece.error : (piece.error.message ?? '')), 'bad');
          again = !confirmRule && !!piece.rule && againstRule(piece.rule);
        } else if (typeof piece.delta === 'string') {
          pending += piece.delta;
          frame ||= requestAnimationFrame(flush);
        }
      }
      if (!failed) {
        // The draft goes, what is in the field stays: a reload starts empty.
        keep(DRAFT_KEY, '');
        this.status = note(t('done'), 'ok');
      }
    } catch (err) {
      this.status = err instanceof DOMException && err.name === 'AbortError' ? note(t('aborted')) : note(t('error') + errorText(err), 'bad');
    } finally {
      flush();
      this.busy = false;
      this.#abort = null;
      void usage.changed(); // the server logged this request
    }
    return again ? this.send(true) : true;
  }
  stop(): void {
    this.#abort?.abort();
  }
}
export const ask = new Ask();
