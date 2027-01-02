// The hub between sessions of different accounts (docs/HUB.md): its switches, participants, the role, the last messages.
import type { Archive, Door, Message, Participant, Plan, Rule } from './hub.ts';
import { t } from './i18n.ts';
import { note, type Note } from './note.ts';
import { call, CallError, errorText } from './session.svelte.ts';

interface Overview {
  enabled: boolean;
  log_text: boolean;
  /** A yes to `request` may come from the chat too. */
  chat_confirm: boolean;
  log_error: string;
  remote: Door;
  orchestrator: string | null;
  term: number;
  /** The one that holds the role is asked to give it to this one. */
  handover: { to: string; since: string } | null;
  /** A session asks to give the role to `to`; nothing moves before the person says yes. */
  request: { by: string; to: string; since: string } | null;
  waiting_for_orchestrator: number;
  participants: Participant[];
}

class Hub {
  data = $state.raw<Overview | null>(null);
  messages = $state.raw<readonly Message[]>([]);
  plan = $state.raw<Plan | null>(null);
  archive = $state.raw<Archive | null>(null);
  status = $state.raw<Note>(note(''));
  /** A secret just made: shown until the person is done with it, kept nowhere else. */
  secret = $state.raw<{ id: string; value: string } | null>(null);
  /** The page of the hub is seen: nothing is read for it otherwise. */
  #shown = false;
  /** One read after the other: an older answer never comes last. */
  #reads: Promise<void> = Promise.resolve();

  show(): () => void {
    this.#shown = true;
    void this.load();
    return () => {
      this.#shown = false;
    };
  }
  changed(): void {
    if (this.#shown) void this.load();
  }
  load(): Promise<void> {
    const read = () => this.#read();
    return (this.#reads = this.#reads.then(read, read));
  }
  async #read(): Promise<void> {
    try {
      const [data, recent, plan, archive] = await Promise.all([
        call<Overview>('GET', '/hub'),
        call<{ messages: Message[] }>('GET', '/hub/recent'),
        call<Plan>('GET', '/hub/accounts'),
        call<Archive>('GET', '/hub/archive'),
      ]);
      this.data = data;
      this.messages = recent.messages;
      this.plan = plan;
      this.archive = archive;
    } catch (err) {
      this.status = note(t('error') + errorText(err), 'bad');
    }
  }

  /** Resolves to the answer, or to null when it failed; the page shows the state of the server either way. */
  async #change<T>(method: string, path: string, body: object | undefined, done: string): Promise<T | null> {
    let answer: T | null = null;
    try {
      answer = await call<T>(method, '/hub' + path, body);
      this.status = note(done, 'ok');
    } catch (err) {
      const stale = (path === '/orchestrator' || path === '/handover' || path === '/request') && err instanceof CallError && err.http === 409;
      this.status = note(stale ? t('hub_role_stale') : t('error') + errorText(err), 'bad');
    }
    await this.load();
    return answer;
  }

  async set(body: { enabled?: boolean; log_text?: boolean; chat_confirm?: boolean }): Promise<void> {
    await this.#change('PUT', '', body, t('job_settings_saved'));
  }
  async allow(id: string, what: { private_ok: boolean } | { remote_ok: boolean }): Promise<void> {
    await this.#change('PUT', '/participants/' + id, what, t('job_settings_saved'));
  }
  async setDoor(body: { open: boolean; address?: string; port?: number }): Promise<void> {
    await this.#change('PUT', '/remote', body, t(body.open ? 'door_opened' : 'door_closed'));
  }
  async setArchive(body: { on: boolean; folder?: string; name?: string; texts?: boolean }): Promise<void> {
    await this.#change('PUT', '/archive', body, t(body.on ? 'archive_started' : 'archive_stopped'));
  }
  async archiveNow(): Promise<void> {
    await this.#change('POST', '/archive', undefined, t('archive_asked'));
  }
  async setStrategy(strategy: string): Promise<void> {
    await this.#change('PUT', '/accounts', { strategy }, t('job_settings_saved'));
  }
  /** A preset is the strategy with the rules of all accounts. Resolves to whether it went well. */
  async preset(what: 'save' | 'apply' | 'delete', name: string): Promise<boolean> {
    return (await this.#change('PUT', '/accounts', { [what + '_preset']: name }, t('job_settings_saved'))) !== null;
  }
  /** Resolves to whether it was saved. */
  async setRule(id: string, rule: Rule): Promise<boolean> {
    return (await this.#change('PUT', `/participants/${id}/rule`, rule, t('job_settings_saved'))) !== null;
  }
  async assign(id: string): Promise<void> {
    const body = { participant: id || null, if_term: this.data?.term ?? 0 };
    await this.#change('PUT', '/orchestrator', body, id ? t('hub_role_given', { id }) : t('hub_role_taken'));
  }
  /** Asks the orchestrator to give the role to `id` with its report; null takes that back. */
  async askHandover(id: string | null): Promise<void> {
    const body = { participant: id, if_term: this.data?.term ?? 0 };
    await this.#change('PUT', '/handover', body, id ? t('hub_handover_asked', { id }) : t('hub_handover_off'));
  }
  /** No to what a session asked for. */
  async declineRole(): Promise<void> {
    await this.#change('DELETE', '/request', undefined, t('hub_request_declined'));
  }
  /** Resolves to whether there is a secret to show. */
  async add(body: object): Promise<boolean> {
    return this.#made(await this.#change('POST', '/participants', body, t('hub_added')));
  }
  async renew(id: string): Promise<boolean> {
    return this.#made(await this.#change('POST', `/participants/${id}/secret`, {}, t('hub_renewed', { id })));
  }
  #made(answer: { id: string; secret: string } | null): boolean {
    if (!answer) return false;
    this.secret = { id: answer.id, value: answer.secret };
    return true;
  }
  async remove(id: string): Promise<void> {
    const gone = await this.#change('DELETE', '/participants/' + id, undefined, t('hub_removed', { id }));
    if (gone && this.secret?.id === id) this.secret = null;
  }
}
export const hub = new Hub();
