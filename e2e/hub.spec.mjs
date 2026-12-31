import { expect, test } from './load-guard.mjs';
import { sideways, violations } from './places.mjs';
import { startServer } from '../tests/helpers/server.mjs';

// The page of the hub against the real server: a person sets it up without a line of code, and nothing a session writes
// is more than text. The rules themselves are tested in tests/hub-api.test.mjs.
test.use({ locale: 'en-US', timezoneId: 'UTC', permissions: ['clipboard-read', 'clipboard-write'] });

const EVIL = '<img src=x onerror=alert(1)> ' + 'x'.repeat(300);
let server;
test.beforeEach(async () => {
  server = await startServer();
});
test.afterEach(async () => {
  await server?.stop?.();
});

const overview = async () => (await server.get('/hub')).json;
const as = (secret) => ({ Authorization: `Bearer ${secret}` });
const person = (page, id) => page.locator(`#hub-participants [data-id="${id}"]`);

async function open(page) {
  await page.goto(await server.dashboardUrl('view=hub'));
  await expect(page.getByRole('heading', { name: 'Hub', level: 1 })).toBeVisible();
  await expect(page.locator('#hub-enabled')).toBeVisible();
}
/** Adds a participant in the form; resolves to its secret, as the page shows it. */
async function add(page, id, { isPrivate = false } = {}) {
  const form = page.getByRole('form', { name: 'Add a participant' });
  await form.getByLabel('Id', { exact: true }).fill(id);
  if (isPrivate) await form.getByLabel('May get private messages').check();
  await form.getByRole('button', { name: 'Add' }).dblclick();
  await expect(page.getByRole('heading', { name: `Secret of ${id}` })).toBeFocused();
  return page.locator('#hub-secret > code').innerText();
}
async function give(page, id) {
  await page.getByLabel('Orchestrator', { exact: true }).selectOption(id);
  await page.getByRole('button', { name: 'Give the role' }).click();
  await expect(page.locator('#hub-status')).toHaveText(id ? `${id} is the orchestrator now.` : 'Nobody holds the role.');
}

test('a person sets the hub up, and two sessions talk', async ({ page }) => {
  await open(page);
  await expect(page.locator('#hub-enabled')).not.toBeChecked();
  await page.locator('#hub-enabled').check();
  await expect(page.locator('#hub-status')).toHaveText('Saved.');
  const boss = await add(page, 'boss', { isPrivate: true });
  expect(boss).toMatch(/^[0-9a-f]{64}$/);
  await page.getByRole('button', { name: 'Copy the secret' }).click();
  await expect(page.locator('#hub-secret').getByText('Copied', { exact: true })).toBeVisible();
  expect(await page.evaluate(() => navigator.clipboard.readText())).toBe(boss);
  // The entry for the session leads to this server, and holds no secret.
  await page.getByRole('button', { name: 'Copy the entry' }).click();
  await expect.poll(() => page.evaluate(() => navigator.clipboard.readText())).toContain('mcpServers');
  const config = await page.evaluate(() => navigator.clipboard.readText());
  expect(JSON.parse(config).mcpServers.hub.url).toBe(`http://127.0.0.1:${server.port}/mcp`);
  expect(config).not.toContain(boss);

  const worker = await add(page, 'worker', { isPrivate: true });
  // A name stands as it was written, not in capitals.
  expect(await person(page, 'worker').getByRole('heading').innerText()).toBe('worker');
  expect((await overview()).participants).toHaveLength(2); // the double clicks made one each
  await page.getByRole('button', { name: 'Done, hide it' }).click();
  await expect(page.locator('#hub-status')).toBeFocused();
  await expect(page.locator('#hub-secret')).toHaveCount(0);
  await page.reload();
  await expect(person(page, 'worker')).toBeVisible();
  expect(await page.content()).not.toContain(worker);

  await give(page, 'boss');
  await expect(person(page, 'boss')).toContainText('Orchestrator');
  // The hook of the session asks: the page says that it can be woken, by itself.
  await expect(person(page, 'boss')).not.toContainText('can be woken');
  await server.post('/hub/wait', { waiter: 'w', start: true }, as(boss));
  await expect(person(page, 'boss')).toContainText('can be woken');
  // It comes in by itself, as text.
  await server.post('/hub/messages', { to: 'orchestrator', kind: 'report', text: EVIL }, as(worker));
  const line = page.locator('#hub-messages li').first();
  await expect(line).toContainText(EVIL);
  await expect(line).toContainText(/worker → orchestrator ·\s+report · private · unread/);
  await expect(person(page, 'boss')).toContainText('1 unread');
  const [{ seq }] = (await server.get('/hub/messages', as(boss))).json.messages;
  await server.post('/hub/messages/ack', { seqs: [seq] }, as(boss));
  await expect(line).toContainText(/· read/);
  await page.locator('#hub-log-text').uncheck();
  await expect(line).toContainText('Text not logged.');
});

test('a new secret and removing ask first; no changes nothing', async ({ page }) => {
  await open(page);
  await page.locator('#hub-enabled').check();
  const old = await add(page, 'a');
  await page.getByRole('button', { name: 'Done, hide it' }).click();
  const works = async (secret) => (await server.get('/hub/me', as(secret))).status;

  await page.getByRole('button', { name: 'New secret a' }).click();
  const dialog = page.getByRole('dialog', { name: 'New secret?' });
  await expect(dialog.getByRole('button', { name: 'Cancel' })).toBeFocused();
  await page.keyboard.press('Escape');
  await expect(dialog).toBeHidden();
  expect(await works(old)).toBe(200);
  await page.getByRole('button', { name: 'New secret a' }).click();
  await dialog.getByRole('button', { name: 'New secret' }).click();
  await expect(page.getByRole('heading', { name: 'Secret of a' })).toBeFocused();
  const fresh = await page.locator('#hub-secret > code').innerText();
  expect([await works(old), await works(fresh)]).toEqual([401, 200]);

  // A message to it that it never read.
  const other = await add(page, 'boss');
  await give(page, 'boss');
  await server.post('/hub/messages', { to: 'a', kind: 'note', text: 'x', private: false }, as(other));
  await page.getByRole('button', { name: 'New secret a' }).click();
  await dialog.getByRole('button', { name: 'New secret' }).click();
  await expect(page.getByRole('heading', { name: 'Secret of a' })).toBeFocused();
  await page.getByRole('button', { name: 'Remove a' }).click();
  await page.getByRole('dialog', { name: 'Remove the participant?' }).getByRole('button', { name: 'Remove' }).click();
  await expect(person(page, 'a')).toHaveCount(0);
  await expect(page.locator('#hub-status')).toBeFocused();
  await expect(page.locator('#hub-messages li').first()).toContainText('never read');
  await expect(page.locator('#hub-secret')).toHaveCount(0); // its secret went with it
  expect(await works(fresh)).toBe(401);
});

test('a role that changed meanwhile is not overwritten', async ({ page }) => {
  await open(page);
  await add(page, 'a');
  await add(page, 'b');
  await page.route(/\/hub\/orchestrator$/, async (route) => {
    // Another dashboard was faster.
    await server.post('/session', {}).then(async ({ json }) => {
      const res = await fetch(`http://127.0.0.1:${server.port}/hub/orchestrator`, {
        method: 'PUT',
        headers: { Authorization: `Bearer ${json.token}`, 'Content-Type': 'application/json' },
        body: JSON.stringify({ participant: 'b', if_term: 0 }),
      });
      expect(res.status).toBe(200);
    });
    await route.continue();
  }, { times: 1 });
  await page.getByLabel('Orchestrator', { exact: true }).selectOption('a');
  await page.getByRole('button', { name: 'Give the role' }).click();
  await expect(page.locator('#hub-status')).toContainText('The role changed meanwhile');
  await expect(page.getByLabel('Orchestrator', { exact: true })).toHaveValue('b');
  expect((await overview()).orchestrator).toBe('b');
});

test('a box shows what the server has when it refused the change', async ({ page }) => {
  await open(page);
  await add(page, 'a');
  await page.route(/\/hub(\/participants\/a)?$/, (route) =>
    (route.request().method() === 'PUT' ? route.fulfill({ status: 503, json: { error: { message: 'no' } } }) : route.continue()));
  for (const box of [page.locator('#hub-enabled'), person(page, 'a').getByLabel('May get private messages')]) {
    await box.click();
    await expect(page.locator('#hub-status')).toHaveText('Error: no');
    await expect(box).not.toBeChecked();
  }
});

test('an id the hub does not take is refused in the form', async ({ page }) => {
  await open(page);
  const form = page.getByRole('form', { name: 'Add a participant' });
  await form.getByLabel('Id', { exact: true }).fill('Not Good');
  await form.getByRole('button', { name: 'Add' }).click();
  expect(await form.getByLabel('Id', { exact: true }).evaluate((el) => el.validity.patternMismatch)).toBe(true);
  expect((await overview()).participants).toHaveLength(0);
});

for (const scheme of ['light', 'dark']) {
  test(`axe and the width of a phone, ${scheme}`, async ({ page }) => {
    await page.emulateMedia({ colorScheme: scheme, reducedMotion: 'reduce' });
    await open(page);
    await page.locator('#hub-enabled').check();
    const secret = await add(page, 'a'.repeat(40), { isPrivate: true });
    await server.post('/hub/messages', { to: 'orchestrator', kind: 'note', text: EVIL }, as(secret));
    await expect(page.locator('#hub-messages')).toContainText('onerror');
    expect(await violations(page)).toEqual([]);
    await page.setViewportSize({ width: 360, height: 800 });
    const { extra, past } = await sideways(page);
    expect(extra, past.join(' ')).toBeLessThanOrEqual(0);
    expect(past).toEqual([]);
    await page.getByRole('button', { name: /^Remove/ }).click();
    expect(await violations(page)).toEqual([]);
  });
}
