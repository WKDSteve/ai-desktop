import http from 'node:http';
import { expect, test } from './load-guard.mjs';
import { openOptions, rows, violations } from './places.mjs';
import { startServer } from '../tests/helpers/server.mjs';

// A scheduled run in the list of the work against the real server and a stand-in for Ollama: off by default, nothing of an answer is
// carried out, a cloud model asks first. The rules themselves are tested in tests/schedule-api.test.mjs.
test.use({ locale: 'en-US', timezoneId: 'UTC' });

const ANSWER = '<img src=x onerror=alert(1)> all quiet';
let ollama;
let server;
let silent;
let asked;
test.beforeEach(async () => {
  silent = false;
  asked = 0;
  ollama = http.createServer((req, res) => {
    req.resume();
    if (req.url !== '/api/generate') return res.end('{"models":[{"name":"llama3.1:8b"}]}');
    asked += 1;
    return silent ? undefined : res.end(JSON.stringify({ response: ANSWER, done: true, prompt_eval_count: 12, eval_count: 3 }));
  });
  await new Promise((resolve) => ollama.listen(0, '127.0.0.1', resolve));
  server = await startServer({ env: { AI_DESKTOP_OLLAMA_HOST: `http://127.0.0.1:${ollama.address().port}` } });
});
test.afterEach(async () => {
  await server?.stop?.();
  ollama.closeAllConnections();
  ollama.close();
});

const entries = async () => (await server.get('/schedule')).json.entries;

// Opens the form of a new entry and saves it.
async function open(page, model = 'llama3.1:8b') {
  await page.goto(await server.dashboardUrl());
  await page.getByRole('link', { name: '+ New scheduled run' }).click();
  const card = page.locator('main');
  await card.getByLabel('Name', { exact: true }).fill('Morning <b>overview</b>');
  await card.getByLabel('Prompt').fill('What is up?');
  await card.getByLabel('Model', { exact: true }).fill(model);
  await card.getByRole('button', { name: 'Save' }).dblclick();
  return card;
}

test('an entry starts turned off, runs by hand and shows its answer as text', async ({ page }) => {
  const card = await open(page);
  const line = rows(page, 'entry');
  await expect(line).toHaveCount(1); // the double click made one
  await expect(line).toContainText('Morning <b>overview</b>');
  await expect(line).toContainText('off');
  await expect(line).toHaveAttribute('aria-current', 'true');
  await expect(card.getByRole('button', { name: 'Save' })).toBeEnabled();
  expect(await entries()).toMatchObject([{ kind: 'daily', at: '07:30', source: 'none', enabled: false }]);

  await card.getByRole('button', { name: 'Run' }).click();
  await expect(card.locator('#s-runs')).toContainText(ANSWER);
  await expect(card.locator('#s-runs')).toContainText(/done · llama3\.1:8b · .*15 tokens · 0\.00 USD/);
  await expect(page.locator('#entry-meta')).toContainText('Runs this month: 1, 0.00 USD, 0 without a known price');
  await expect(card.locator('img')).toHaveCount(0);

  // the switch and the entry on: the next run shows
  const options = await openOptions(page, 'Schedule');
  await expect(options.getByLabel('Run on schedule')).not.toBeChecked();
  await options.getByLabel('Run on schedule').check();
  await expect.poll(async () => (await server.get('/schedule')).json.enabled).toBe(true);
  await page.keyboard.press('Escape');
  await card.getByLabel('Turned on').check();
  await card.getByLabel('or every').fill('60');
  await card.getByRole('button', { name: 'Save' }).click();
  await expect(line).toContainText(/\d{4}-\d\d-\d\d \d\d:\d\d/);
  expect(await entries()).toMatchObject([{ kind: 'every', minutes: 60, enabled: true }]);

  // choosing: an empty form for a new one, the stored fields for the entry
  await page.getByRole('link', { name: '+ New scheduled run' }).click();
  await expect(card.getByLabel('Name', { exact: true })).toHaveValue('');
  await expect(card.getByRole('button', { name: 'Discard' })).toBeHidden();
  await line.click();
  await expect(card.getByLabel('Prompt')).toHaveValue('What is up?');
  await expect(card.getByLabel('or every')).toHaveValue('60');
  await expect(card.getByLabel('Turned on')).toBeChecked();

  page.once('dialog', (dialog) => dialog.dismiss());
  await card.getByRole('button', { name: 'Discard' }).click();
  expect(await entries()).toHaveLength(1);
  page.once('dialog', (dialog) => dialog.accept());
  await card.getByRole('button', { name: 'Discard' }).click();
  await expect(line).toHaveCount(0);
  await expect(page.locator('#ask-prompt')).toBeVisible();
  expect(await entries()).toEqual([]);
});

test('a model that is not local asks first; no means it stays off', async ({ page }) => {
  const asked = [];
  let yes = false;
  page.on('dialog', (dialog) => {
    asked.push(dialog.message());
    return yes ? dialog.accept() : dialog.dismiss();
  });
  const card = await open(page, 'gpt-4o');  // kept without a question while it is off
  await expect(rows(page, 'entry')).toHaveCount(1);
  await card.getByLabel('Turned on').check();
  await card.getByRole('button', { name: 'Save' }).click();
  await expect.poll(() => asked.length).toBe(1);
  expect(asked[0]).toContain('gpt-4o is not local');
  expect(await entries()).toMatchObject([{ enabled: false }]);
  await expect(card.getByLabel('Turned on')).toBeChecked();
  yes = true;
  await card.getByRole('button', { name: 'Save' }).click();
  await expect.poll(async () => (await entries())[0].enabled).toBe(true);
  expect(await entries()).toMatchObject([{ model: 'gpt-4o', local: false }]);
});

test('a refusal says why, and Stop ends a run', async ({ page }) => {
  const card = await open(page, 'claude-code');
  await expect(card.locator('#s-status')).toContainText('is not possible');
  await card.getByLabel('Model', { exact: true }).fill('llama3.1:8b');
  await card.getByRole('button', { name: 'Save' }).click();
  await expect(card.locator('#s-status')).toHaveText('');
  silent = true;
  await card.getByRole('button', { name: 'Run' }).click();
  await expect.poll(() => asked).toBe(1);  // stopped before that, it was only waiting: no run to show
  await card.getByRole('button', { name: 'Stop' }).click();
  await expect(card.locator('#s-runs')).toContainText('cancelled');
  await expect(card.getByRole('button', { name: 'Run' })).toBeVisible();
});

test('a slow answer from before never takes the place of a newer one', async ({ page }) => {
  const card = await open(page);
  await expect(card.getByRole('button', { name: 'Run' })).toBeVisible();
  let slow = true;
  await page.route(/\/schedule\/[0-9a-f]{16}$/, async (route) => {
    const wait = slow;
    slow = false;
    const response = await route.fetch();
    if (wait) await new Promise((resolve) => setTimeout(resolve, 2000));
    await route.fulfill({ response });
  });
  // away and back: the entry is read again
  await page.getByRole('tab', { name: 'New question' }).click();
  await rows(page, 'entry').click();
  await expect.poll(() => slow).toBe(false);
  await card.getByRole('button', { name: 'Run' }).click();
  await expect(card.locator('#s-runs')).toContainText('all quiet');
  await page.waitForTimeout(2500);
  await expect(card.locator('#s-runs')).toContainText('all quiet', { timeout: 100 });
});

for (const colorScheme of ['light', 'dark']) {
  test(`an entry has no axe violation and does not scroll sideways, ${colorScheme}`, async ({ page }) => {
    await page.emulateMedia({ colorScheme, reducedMotion: 'reduce' });
    const card = await open(page);
    await card.getByRole('button', { name: 'Run' }).click();
    await expect(card.locator('#s-runs')).toContainText('all quiet');
    expect(await violations(page)).toEqual([]);
    await page.setViewportSize({ width: 360, height: 800 });
    await page.waitForTimeout(300);
    expect(await violations(page)).toEqual([]);
    expect(await page.evaluate(() => document.documentElement.scrollWidth)).toBeLessThanOrEqual(360);
    expect(await card.locator('#s-form').evaluate((form) => form.scrollWidth - form.clientWidth)).toBe(0);
  });
}
