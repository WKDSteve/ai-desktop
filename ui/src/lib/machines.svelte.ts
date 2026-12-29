// The machines of testing.nvim (GET /machines), read-only; 404: there is no testing.nvim.
import { call } from './session.svelte.ts';

export interface Machine {
  label: string;
  state: string;
  current?: { what?: string; repo?: string; since?: string };
  stats?: { runs_7d?: number; green_7d?: number };
}

class Machines {
  list = $state.raw<readonly Machine[] | null>(null);
  asked = $state(false);

  async load(): Promise<void> {
    try {
      this.list = (await call<{ machines?: Machine[] }>('GET', '/machines')).machines ?? [];
    } catch {
      this.list = null;
    }
    this.asked = true;
  }
}
export const machines = new Machines();
