import assert from 'node:assert/strict';
import { test } from 'node:test';
import { mcpConfig, waitingFor, type Participant } from './hub.ts';

test('the entry for a session names the variable of the secret, not a secret', () => {
  const { hub } = JSON.parse(mcpConfig('http://127.0.0.1:8080')).mcpServers;
  assert.deepEqual(hub, {
    type: 'http',
    url: 'http://127.0.0.1:8080/mcp',
    headers: { Authorization: 'Bearer ${AI_DESKTOP_HUB_SECRET}' },
  });
});

test('what was sent to the role waits for whoever holds it', () => {
  const one = { id: 'a', waiting: 2 } as Participant;
  assert.equal(waitingFor(one, 'a', 3), 5);
  assert.equal(waitingFor(one, 'b', 3), 2);
  assert.equal(waitingFor(one, null, 3), 2);
});
