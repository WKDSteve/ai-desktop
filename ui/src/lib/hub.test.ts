import assert from 'node:assert/strict';
import { test } from 'node:test';
import { copyOf, daysText, mcpConfig, serveCommand, waitingFor, type Participant } from './hub.ts';

test('the entry for a session names the variable of the secret, not a secret', () => {
  const { hub } = JSON.parse(mcpConfig('http://127.0.0.1:8080')).mcpServers;
  assert.deepEqual(hub, {
    type: 'http',
    url: 'http://127.0.0.1:8080/mcp',
    headers: { Authorization: 'Bearer ${AI_DESKTOP_HUB_SECRET}' },
  });
});

test('the command serves a port that Funnel cannot make public', () => {
  assert.equal(serveCommand(8091), 'tailscale serve --bg --https=8444 8091');
});

test('what was sent to the role waits for whoever holds it', () => {
  const one = { id: 'a', waiting: 2 } as Participant;
  assert.equal(waitingFor(one, 'a', 3), 5);
  assert.equal(waitingFor(one, 'b', 3), 2);
  assert.equal(waitingFor(one, null, 3), 2);
});

test('days in a row are one range', () => {
  const text = (days: number[]) => daysText(days, String);
  assert.equal(text([1, 2, 3, 4, 5, 6]), '1–6');
  assert.equal(text([1, 2, 4, 6, 7]), '1, 2, 4, 6, 7');
  assert.equal(text([1, 3, 4, 5, 7]), '1, 3–5, 7');
  assert.equal(text([]), '');
});

test('what is typed into the form does not reach the rule of the server', () => {
  const rule = { threshold: 75, order: 50, times: [{ days: [1], from: '00:00', to: '05:00' }] };
  const copy = copyOf(rule);
  copy.times[0]!.days.push(2);
  copy.times.push({ days: [3], from: '', to: '' });
  assert.deepEqual(rule.times, [{ days: [1], from: '00:00', to: '05:00' }]);
});
