import assert from 'node:assert/strict';
import { test } from 'node:test';
import type { Branch } from './branches.svelte.ts';
import type { Job } from './jobs.svelte.ts';
import type { Entry } from './schedule.svelte.ts';
import { STRINGS } from './strings.ts';
import { sectionOfEntry, sectionOfJob, sortWork } from './work.ts';

const job = (over: object) => ({ id: 'j', status: 'done', ...over }) as unknown as Job;
const entry = (over: object) => ({ id: 'e', running: false, waiting: false, paused: false, ...over }) as unknown as Entry;

test('a job stands where it needs something of the person', () => {
  const cases: [object, string][] = [
    [{ status: 'prefilled' }, 'needs'],
    [{ status: 'needs_confirmation' }, 'needs'],
    [{ status: 'done', image: { state: 'ready' } }, 'needs'],
    [{ status: 'done', image: { state: 'accepted' } }, 'ended'],
    [{ status: 'running' }, 'running'],
    [{ status: 'done' }, 'ended'],
    [{ status: 'failed' }, 'ended'],
    [{ status: 'cancelled' }, 'ended'],
    [{ status: 'something new' }, 'ended'],
  ];
  for (const [over, section] of cases) assert.equal(sectionOfJob(job(over)), section, JSON.stringify(over));
});

test('a scheduled run is planned, running, or paused and in need of somebody', () => {
  assert.equal(sectionOfEntry(entry({})), 'planned');
  assert.equal(sectionOfEntry(entry({ running: true, paused: true })), 'running');
  assert.equal(sectionOfEntry(entry({ waiting: true })), 'running');
  assert.equal(sectionOfEntry(entry({ paused: true })), 'needs');
});

test('nothing is lost or doubled, and a branch always waits', () => {
  const branch = {} as Branch;
  const out = sortWork([job({ id: 'a', status: 'prefilled' }), job({ id: 'b' })], [entry({ id: 'c' })], [{ id: 'd', branch }]);
  assert.deepEqual(
    Object.fromEntries(Object.entries(out).map(([section, items]) => [section, items.map((item) => `${item.kind} ${item.id}`)])),
    { needs: ['job a', 'branch d'], running: [], planned: ['entry c'], ended: ['job b'] },
  );
});

test('every text has both languages, with the same holes', () => {
  const holes = (text: string) => (text.match(/\{\w+\}/g) ?? []).sort();
  for (const [key, pair] of Object.entries(STRINGS)) {
    assert.equal(pair.length, 2, key);
    assert.ok(pair[0] && pair[1], key);
    assert.deepEqual(holes(pair[0]), holes(pair[1]), key);
  }
});
