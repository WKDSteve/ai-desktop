// The event stream of the server (GET /events): it says that a job or the schedule changed.
import { whenVisible } from 'appkit-ui/visible';
import { api } from './session.svelte.ts';
import { streamObjects } from './stream.ts';

export interface ServerEvent {
  type: string;
  message: unknown;
}

class Events {
  state = $state<'connecting' | 'connected' | 'disconnected'>('connecting');

  /**
   * Reads the stream for as long as the page lives. The server sends what happens from the connection on, so
   * `onConnect` reads what happened before it, each time.
   */
  async follow(onConnect: () => void, onEvent: (event: ServerEvent) => void): Promise<never> {
    for (;;) {
      try {
        const res = await api('/events');
        if (!res.ok || !res.body) throw new Error('HTTP ' + res.status);
        this.state = 'connected';
        onConnect();
        for await (const event of streamObjects<ServerEvent>(res.body)) onEvent(event);
      } catch {
        // said by the state
      }
      this.state = 'disconnected';
      // Every 3 s: a restarted server is back within seconds, and each failed connect is a line in the browser's
      // console. A hidden page waits until it is seen.
      await new Promise((resolve) => setTimeout(resolve, 3000));
      await whenVisible();
    }
  }
}
export const events = new Events();
