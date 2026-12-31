// What the hub hands to a session, and how its lists read (no state: hub.svelte.ts).

/** The name of the environment variable a session keeps its secret in (docs/HUB.md). */
export const SECRET_ENV = 'AI_DESKTOP_HUB_SECRET';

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
