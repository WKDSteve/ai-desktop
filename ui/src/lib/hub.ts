// What the hub hands to a session, and how its lists read (no state: hub.svelte.ts).

/** The name of the environment variable a session keeps its secret in (docs/HUB.md). */
export const SECRET_ENV = 'AI_DESKTOP_HUB_SECRET';

/** Names the hub on another computer to `ai-desktop hub-wait` and `hub-limits`. */
export const URL_ENV = 'AI_DESKTOP_HUB_URL';

/** The door for sessions on other computers. */
export interface Door {
  open: boolean;
  address: string;
  port: number;
  /** It really stands open; else `error` may say why not. */
  listening: boolean;
  error: string;
}
/** The durable copy in a git repository; `saved`: when it last went well since ai-desktop started. */
export interface Archive {
  on: boolean;
  folder: string;
  name: string;
  texts: boolean;
  busy: boolean;
  saved: string;
  error: string;
}
/** What the person runs once: Tailscale takes 8444 in the tailnet, a port that its Funnel cannot make public. */
export const serveCommand = (port: number): string => `tailscale serve --bg --https=8444 ${port}`;

/** The entry of the hub for `.mcp.json` or `--mcp-config`: it names the variable, never the secret. */
export const mcpConfig = (origin: string): string =>
  JSON.stringify(
    { mcpServers: { hub: { type: 'http', url: origin + '/mcp', headers: { Authorization: `Bearer \${${SECRET_ENV}}` } } } },
    null,
    2,
  );

export interface Participant {
  id: string;
  name: string;
  provider: string;
  account: string;
  private_ok: boolean;
  remote_ok: boolean;
  created: string;
  last_seen: string;
  wakeable: boolean;
  waiting: number;
}
export interface Message {
  seq: number;
  from: string;
  to: string;
  kind: string;
  /** null: the texts are not kept. */
  text: string | null;
  created: string;
  private: boolean;
  waiting: boolean;
  read: boolean;
}

/** What waits for a participant: its own box, and that of the role while it holds it. */
export const waitingFor = (one: Participant, orchestrator: string | null, forRole: number): number =>
  one.waiting + (one.id === orchestrator ? forRole : 0);

export interface Window {
  used_percentage: number;
  resets_at: string | null;
}
/** When an account may be used: the days (1 = Monday), and from when to when. An end not after the start is the next day's. */
export interface Time {
  days: number[];
  from: string;
  to: string;
}
export interface Rule {
  threshold: number;
  order: number;
  times: Time[];
}
export interface Account {
  provider: string;
  account: string;
  participants: { id: string; wakeable: boolean }[];
  orchestrates: boolean;
  state: string;
  usable: boolean;
  used_percentage: number | null;
  five_hour: Window | null;
  seven_day: Window | null;
  reported: string | null;
  free_again: string | null;
  rule: Rule;
}

/** What GET /hub/accounts says. `preset`: the one whose strategy and rules are those of now. */
export interface Plan {
  strategy: string;
  presets: string[];
  preset: string | null;
  accounts: Account[];
}
export const STRATEGIES = ['most-free-first', 'fill-first', 'mixed'];
export const DAYS = [1, 2, 3, 4, 5, 6, 7];

/** A rule as the form holds it, apart from the one on the server. */
export const copyOf = (rule: Rule): Rule => ({ ...rule, times: rule.times.map((time) => ({ ...time, days: [...time.days] })) });

/** The days as text, neighbours together: "Mon–Wed, Sat". `name` gives the short name of a day. */
export function daysText(days: readonly number[], name: (day: number) => string): string {
  const parts: string[] = [];
  for (let at = 0; at < days.length; ) {
    let end = at;
    while (end + 1 < days.length && days[end + 1] === days[end]! + 1) end++;
    if (end - at < 2) for (let i = at; i <= end; i++) parts.push(name(days[i]!));
    else parts.push(`${name(days[at]!)}–${name(days[end]!)}`);
    at = end + 1;
  }
  return parts.join(', ');
}
