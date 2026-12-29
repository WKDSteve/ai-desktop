import { existsSync, mkdtempSync, readFileSync, writeFileSync } from 'node:fs';
import http from 'node:http';
import os from 'node:os';
import path from 'node:path';
import { expect, test } from './load-guard.mjs';
import { removeTree } from '../tests/helpers/remove-tree.mjs';
import { status, violations } from './places.mjs';
import { startServer } from '../tests/helpers/server.mjs';

// The page "Models" of the options against the real server: what is typed is read by the server and shown before it is kept. What the
// rule does to a run is tested in tests/model-rule.test.mjs.
test.use({ locale: 'en-US', timezoneId: 'UTC' });

let ollama;
let server;
let dir;
let asked;
test.beforeEach(async () => {
  asked = 0;
  ollama = http.createServer((req, res) => {
    req.resume();
    if (req.url !== '/api/generate') return res.end('{"models":[{"name":"llama3.1:8b"}]}');
    asked += 1;
    return res.end(JSON.stringify({ response: 'all quiet', done: true }) + '\n');
  });
  await new Promise((resolve) => ollama.listen(0, '127.0.0.1', resolve));
  dir = mkdtempSync(path.join(os.tmpdir(), 'ai-desktop-rule-'));
  server = await startServer({ configDir: dir, env: { AI_DESKTOP_OLLAMA_HOST: `http://127.0.0.1:${ollama.address().port}` } });
});
test.afterEach(async () => {
  await server?.stop?.();
  ollama.closeAllConnections();
  ollama.close();
  await removeTree(dir);
});

const file = () => path.join(dir, 'model-rule.json');
const kept = () => (existsSync(file()) ? JSON.parse(readFileSync(file(), 'utf8')).text : null);

async function open(page) {
  await page.goto(await server.dashboardUrl());
  await status(page, 'models').getByRole('button').click();
  const card = page.locator('#rule-form');
  await expect(card.locator('#rule-state')).toHaveText('No rule: every model is allowed.');
  return { card, field: card.getByRole('textbox', { name: 'Models' }), state: card.locator('#rule-state') };
}

test('the status bar opens the page, which says what a text would do, and keeps it with Enter', async ({ page }) => {
  const { card, field, state } = await open(page);
  await expect(card).toContainText('Sessions of the Claude app only read it and are not blocked.');
  await field.fill('bevorzugt Opus, kein Fable');
  await expect(state).toHaveText('Would be in force: Fable off · Opus preferred.');
  expect(kept()).toBe(null);
  await field.press('Enter');
  await expect(state).toHaveText(/^In force: Fable off · Opus preferred · since \d.*\.$/);
  expect(kept()).toBe('bevorzugt Opus, kein Fable');
  await expect(status(page, 'models')).toContainText('Fable off, Opus preferred');
  await page.reload();
  await status(page, 'models').getByRole('button').click();
  await expect(field).toHaveValue('bevorzugt Opus, kein Fable');

  await field.fill('');
  await card.getByRole('button', { name: 'Save' }).click();
  await expect(state).toHaveText('No rule: every model is allowed.');
  expect(kept()).toBe(null);
});

test('a part that is not understood is named, with what it does, as text', async ({ page }) => {
  const { field, state } = await open(page);
  await field.fill('only Sonnet, no Opus <img src=x>');
  await expect(state).toHaveText('Would be in force: only Sonnet. Not understood: “no Opus <img src=x>”. Only after a question: Opus.');
  await expect(state.locator('img')).toHaveCount(0);
});

test('a rule another program set meanwhile is shown and not written over', async ({ page }) => {
  const { card, field, state } = await open(page);
  await field.fill('no Fable');
  writeFileSync(file(), JSON.stringify({ schema: 1, text: 'only Sonnet', set_at: '2026-12-25T12:00:00Z', set_by: 'tasks' }));
  await card.getByRole('button', { name: 'Save' }).click();
  await expect(state).toContainText('Changed meanwhile, nothing was saved. In force: only Sonnet');
  await expect(field).toHaveValue('no Fable');
  expect(kept()).toBe('only Sonnet');
  await card.getByRole('button', { name: 'Save' }).click();
  await expect(state).toContainText('In force: Fable off');
  expect(kept()).toBe('no Fable');
});

test('what is typed while the rule still loads is kept', async ({ page }) => {
  let answer;
  const held = new Promise((resolve) => { answer = resolve; });
  await page.route('**/model-rule', async (route) => { await held; await route.continue(); });
  await page.goto(await server.dashboardUrl());
  await status(page, 'models').getByRole('button').click();
  await page.locator('#rule-text').fill('no Fable');
  writeFileSync(file(), JSON.stringify({ schema: 1, text: 'only Sonnet' }));
  const loaded = page.waitForResponse('**/model-rule');
  answer();
  await loaded;
  await expect(page.locator('#rule-state')).toContainText('Would be in force: Fable off');
  await expect(page.locator('#rule-text')).toHaveValue('no Fable');
});

test('a file that cannot be read is said, and can be written over', async ({ page }) => {
  writeFileSync(file(), '{ half');
  await page.goto(await server.dashboardUrl());
  await expect(status(page, 'models')).toContainText('rule not readable');
  await status(page, 'models').getByRole('button').click();
  const state = page.locator('#rule-state');
  await expect(state).toHaveText('Not readable, no cloud model starts by itself: it is no JSON object');
  await page.locator('#rule-text').fill('no Fable');
  await page.locator('#rule-text').press('Enter');
  await expect(state).toContainText('In force: Fable off');
});

test('Ask: the rule asks first, once, and only a yes sends the prompt', async ({ page }) => {
  const { field, state } = await open(page);
  await field.fill('no local model');
  await field.press('Enter');
  await expect(state).toContainText('local off');
  const questions = [];
  let answer = false;
  page.on('dialog', (dialog) => {
    questions.push(dialog.message());
    return answer ? dialog.accept() : dialog.dismiss();
  });
  await page.locator('#ask-prompt').fill('hi');
  await page.locator('#ask-model').fill('llama3.1:8b');
  await page.locator('#ask-send').click();
  await expect(page.locator('#ask-status')).toContainText('is off by the model rule');
  await expect(page.locator('#ask-send')).toBeEnabled();
  expect(questions).toEqual(['The model rule “no local model” is against it. Start llama3.1:8b anyway?']);
  expect(asked).toBe(0);
  answer = true;
  await page.locator('#ask-send').click();
  await expect(page.locator('#ask-output')).toHaveText('all quiet');
  expect(asked).toBe(1);
  expect(questions).toHaveLength(2);
});

test('a job: the rule asks first, once, and only a yes runs it', async ({ page }) => {
  const { field, state } = await open(page);
  await field.fill('no local model');
  await field.press('Enter');
  await expect(state).toContainText('local off');
  const { json } = await server.post('/jobs', {
    source: 'tasks.nvim', task_id: 'demo/one', title: 'One', vault: dir, markdown: '# One\n', area: 'demo', mode: 'prefill',
  });
  await page.goto(`${server.url ?? `http://127.0.0.1:${server.port}`}/#job=${json.job_id}`);
  await page.locator('#job-model').fill('llama3.1:8b');
  page.once('dialog', (dialog) => dialog.dismiss());
  await page.locator('#job-run').click();
  await expect(page.locator('#job-status')).toContainText('is off by the model rule');
  // A late event of the job reads it again and does not write over the reason.
  const read = page.waitForResponse(`**/jobs/${json.job_id}`);
  await page.evaluate(() => dispatchEvent(new HashChangeEvent('hashchange')));
  await (await read).finished();
  await page.waitForTimeout(300);
  await expect(page.locator('#job-status')).toContainText('is off by the model rule');
  expect(asked).toBe(0);
  page.once('dialog', (dialog) => dialog.accept());
  await page.locator('#job-run').click();
  await expect(page.locator('#job-output')).toContainText('all quiet');
  expect(asked).toBe(1);
});

test('a file that cannot be read: the question says so and names the model', async ({ page }) => {
  writeFileSync(file(), '{ half');
  await page.goto(await server.dashboardUrl());
  const asks = page.waitForEvent('dialog');
  await page.locator('#ask-prompt').fill('hi');
  await page.locator('#ask-model').fill('claude-opus-5-5');
  const click = page.locator('#ask-send').click();
  const dialog = await asks;
  expect(dialog.message()).toBe('The model rule is not readable. Start claude-opus-5-5 anyway?');
  await dialog.dismiss();
  await click;
});

test('a chain that loses its local model: the question names the one in the cloud', async ({ page }) => {
  await server.put('/settings', { fallback_chain: 'llama3.1:8b, claude-opus-5-5' });
  const { field, state } = await open(page);
  await field.fill('no local model');
  await field.press('Enter');
  await expect(state).toContainText('local off');
  const asks = page.waitForEvent('dialog');
  await page.locator('#ask-prompt').fill('hi');
  const click = page.locator('#ask-send').click();
  const dialog = await asks;
  expect(dialog.message()).toContain('Start claude-opus-5-5 anyway?');
  await dialog.dismiss();
  await click;
  expect(asked).toBe(0);
});

test('a private job: the question names the model that starts, not the one in the field', async ({ page }) => {
  const { field, state } = await open(page);
  await field.fill('no Fable');
  await field.press('Enter');
  await expect(state).toContainText('Fable off');
  const { json } = await server.post('/jobs', {
    source: 'tasks.nvim', task_id: 'demo/one', title: 'One', vault: dir, markdown: '# One\n', area: 'demo', mode: 'prefill', private: true,
  });
  await page.goto(`${server.url ?? `http://127.0.0.1:${server.port}`}/#job=${json.job_id}`);
  await page.locator('#job-model').fill('claude-code');
  await page.locator('#job-run').click();
  await expect(page.locator('#job-confirm-text')).toContainText('claude-code:opus');
});

for (const colorScheme of ['light', 'dark']) {
  test(`the page has no accessibility finding and fits a phone (${colorScheme})`, async ({ page }) => {
    await page.emulateMedia({ colorScheme });
    await page.setViewportSize({ width: 360, height: 740 });
    const { field, state } = await open(page);
    await field.fill('prefer Opus, no Fable until Monday');
    await expect(state).toContainText('Not understood');
    expect(await violations(page)).toEqual([]);
    expect(await page.evaluate(() => document.documentElement.scrollWidth)).toBeLessThanOrEqual(360);
  });
}
