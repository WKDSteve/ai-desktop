// The login (docs/JOBS.md, "Threat model"): the page trades the ticket in its address (#ticket=<hex>, or
// #job=<id>&ticket=<hex>) for a session token, good until the server ends. localStorage belongs to this origin and port
// alone; a cookie would go to every port of 127.0.0.1.
import { keep, store } from './store.ts';

const TOKEN_KEY = 'ai-desktop.session';

export interface AgainstRule {
  text?: string;
  model?: string;
}

export class CallError extends Error {
  constructor(
    message: string,
    readonly http: number,
    readonly rule?: AgainstRule,
  ) {
    super(message);
  }
}

class Session {
  /** The server wants a login: the page was opened without a ticket, or the server started anew. */
  needsLogin = $state(false);
  #token = store.getItem(TOKEN_KEY);
  #ready: Promise<boolean> = this.#takeTicket();
  #tookOver = false;

  // The ticket leaves the address at once: it is used up, and the address stays in the history. Resolves to whether
  // there is a new token.
  async #takeTicket(): Promise<boolean> {
    const params = new URLSearchParams(location.hash.slice(1));
    const ticket = params.get('ticket');
    if (!ticket) return false;
    params.delete('ticket');
    const rest = params.toString();
    history.replaceState(null, '', location.pathname + location.search + (rest ? '#' + rest : ''));
    try {
      const res = await fetch('/session', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ ticket }),
      });
      if (!res.ok) return false;
      this.#token = ((await res.json()) as { token: string }).token;
      keep(TOKEN_KEY, this.#token);
      this.needsLogin = false;
      return true;
    } catch {
      return false;
    }
  }

  /** ai-desktop opened this tab again: a page that had no valid token reads everything anew. */
  ticketArrived(): void {
    if (!new URLSearchParams(location.hash.slice(1)).has('ticket')) return;
    const wasLoggedOut = !this.#token || this.needsLogin;
    this.#ready = this.#takeTicket();
    void this.#ready.then((ok) => {
      if (ok && wasLoggedOut) location.reload();
    });
  }

  /** Another tab logged in meanwhile: its token is good here too. Whether there is one other than `refused`. */
  #takeKept(refused: string | null): boolean {
    if (this.#token !== refused) return true; // a request next to this one took it
    const kept = store.getItem(TOKEN_KEY);
    if (!kept || kept === refused) return false;
    this.#token = kept;
    this.#tookOver = true;
    return true;
  }

  /** Once after the login of another tab was taken over: what was refused until then is to be read anew. */
  tookOver(): boolean {
    const was = this.#tookOver;
    this.#tookOver = false;
    return was;
  }

  /** fetch() with the session token; a 401 that no login of another tab answers shows how to log in. */
  async api(path: string, options: RequestInit = {}): Promise<Response> {
    await this.#ready;
    const send = (token: string | null): Promise<Response> => {
      const headers = new Headers(options.headers);
      if (token) headers.set('Authorization', 'Bearer ' + token);
      return fetch(path, { ...options, headers });
    };
    const sent = this.#token;
    let res = await send(sent);
    // Refused before any route saw it, so it can go out again. Not loaded anew: the page may hold text nobody saved.
    if (res.status === 401 && this.#takeKept(sent)) {
      res = await send(this.#token);
      if (res.status !== 401) this.needsLogin = false;
    }
    if (res.status === 401) this.needsLogin = true;
    return res;
  }
}

export const session = new Session();
export const api = session.api.bind(session);

/** api() with JSON both ways; throws the error of the server, not a question (`needs_confirmation`). */
export async function call<T>(method: string, path: string, body?: unknown): Promise<T> {
  const res = await api(path, {
    method,
    headers: { 'Content-Type': 'application/json' },
    ...(body === undefined ? {} : { body: JSON.stringify(body) }),
  });
  if (res.status === 204) return {} as T;
  const data = (await res.json().catch(() => ({}))) as { rule?: AgainstRule; status?: string; error?: { message?: string } };
  if (!res.ok && (data.rule || data.status !== 'needs_confirmation')) {
    throw new CallError(data.error?.message || 'HTTP ' + res.status, res.status, data.rule);
  }
  return data as T;
}

export const errorText = (err: unknown): string => (err instanceof Error ? err.message : String(err));
