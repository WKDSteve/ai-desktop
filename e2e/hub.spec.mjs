import { execFileSync } from 'node:child_process';
import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from 'node:fs';
import os from 'node:os';
import path from 'node:path';

import { expect, test } from './load-guard.mjs';
import { sideways, violations } from './places.mjs';
import { freePort, request, startServer } from '../tests/helpers/server.mjs';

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
// The hub shows one section at a time (Sections.svelte): reveal the one an interaction needs. Text assertions read
// through a hidden section, but a click, a fill or toBeVisible needs it shown.
const sec = (page, name) => page.getByRole('tab', { name, exact: true }).click();

async function open(page) {
  await page.goto(await server.dashboardUrl('view=hub'));
  await expect(page.getByRole('heading', { name: 'Hub', level: 1 })).toBeVisible();
  await expect(page.locator('#hub-enabled')).toBeVisible();
}
/** Adds a participant in the form; resolves to its secret, as the page shows it. */
async function add(page, id, { isPrivate = false } = {}) {
  await sec(page, 'Participants');
  const form = page.getByRole('form', { name: 'Add a participant' });
  await form.getByLabel('Id', { exact: true }).fill(id);
  if (isPrivate) await form.getByLabel('May get private messages').check();
  await form.getByRole('button', { name: 'Add' }).dblclick();
  await expect(page.getByRole('heading', { name: `Secret of ${id}` })).toBeFocused();
  return page.locator('#hub-secret > code').innerText();
}
async function give(page, id) {
  await sec(page, 'Role');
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
  await sec(page, 'Participants');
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
  await sec(page, 'Settings');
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
  await sec(page, 'Participants');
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
  await sec(page, 'Role');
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
  for (const [name, box] of [['Settings', page.locator('#hub-enabled')], ['Participants', person(page, 'a').getByLabel('May get private messages')]]) {
    await sec(page, name);
    await box.click();
    await expect(page.locator('#hub-status')).toHaveText('Error: no');
    await expect(box).not.toBeChecked();
  }
});

test('a person lets another computer in, for one participant', async ({ page }) => {
  await open(page);
  await page.locator('#hub-enabled').check();
  const door = await freePort();
  await sec(page, 'Participants');
  const form = page.getByRole('form', { name: 'Other computers' });
  await expect(form).toContainText('tailscale serve --bg --https=8444 8091');
  await expect(page.getByLabel('May connect from another computer')).toHaveCount(0);
  await form.getByLabel('Port on this computer').fill(String(door));
  await form.getByRole('button', { name: 'Copy the command' }).click();
  await expect.poll(() => page.evaluate(() => navigator.clipboard.readText())).toBe(`tailscale serve --bg --https=8444 ${door}`);

  // What the server refuses stays in the form.
  const address = form.getByLabel('Enter the address it names');
  await address.fill('https://pc.example-net.ts.net');
  await form.getByRole('button', { name: 'Let other computers in' }).click();
  await expect(page.locator('#hub-status')).toContainText('serve another port');
  await expect(address).toHaveValue('https://pc.example-net.ts.net');
  await expect(form.getByLabel('Port on this computer')).toHaveValue(String(door));
  await address.fill('https://pc.example-net.ts.net:8444/');
  await address.press('Enter');
  await expect(form).toContainText('Open at https://pc.example-net.ts.net:8444');

  const adding = page.getByRole('form', { name: 'Add a participant' });
  await adding.getByLabel('May connect from another computer').check();
  const secret = await add(page, 'away');
  await expect(page.locator('#hub-secret pre')).toContainText('"url": "https://pc.example-net.ts.net:8444/mcp"');
  await expect(page.locator('#hub-secret')).toContainText('AI_DESKTOP_HUB_URL');
  const from = async () => (await request(door, { pathname: '/hub/me', headers: { Host: 'pc.example-net.ts.net:8444', ...as(secret) } })).status;
  expect(await from()).toBe(200);
  await person(page, 'away').getByLabel('May connect from another computer').uncheck();
  await expect(page.locator('#hub-secret pre')).toContainText('http://127.0.0.1');
  expect(await from()).toBe(403);

  // Another one stays at home.
  await add(page, 'home');
  await expect(person(page, 'home').getByLabel('May connect from another computer')).not.toBeChecked();
  await sec(page, 'Settings');
  await page.locator('#hub-enabled').uncheck();
  await sec(page, 'Participants'); // the door form is read in its own section, not where the switch is
  await expect(form).toContainText('Not open while the hub is turned off.');
  await sec(page, 'Settings');
  await page.locator('#hub-enabled').check();
  await sec(page, 'Participants');
  await expect(form).toContainText('Open at');
  await form.getByRole('button', { name: 'Let no other computer in' }).click();
  await expect(form.getByLabel('Enter the address it names')).toHaveValue('https://pc.example-net.ts.net:8444');
  await expect(from()).rejects.toThrow('ECONNREFUSED');
});

test('the archive is turned on, says how it went, and is turned off', async ({ page }) => {
  const vault = mkdtempSync(path.join(os.tmpdir(), 'ai-desktop-archive-'));
  try {
    const git = (...args) => execFileSync('git', ['-C', vault, ...args], { stdio: 'pipe' });
    git('init', '--quiet');
    await open(page);
    await sec(page, 'Participants');
    const form = page.getByRole('form', { name: 'Archive' });
    const folder = form.getByLabel('Folder of the repository on this computer');
    const name = form.getByLabel('Name of this computer');
    await expect(form.getByLabel('Archive the texts of the messages too')).not.toBeChecked();
    await folder.fill(vault);
    await name.fill('Not Good');
    await name.press('Enter');
    expect(await name.evaluate((el) => el.validity.patternMismatch)).toBe(true);

    // What the server refuses stays in the form.
    await name.fill('pc-one');
    await name.press('Enter');
    await expect(page.locator('#hub-status')).toContainText('ai-vault.json');
    await expect(folder).toHaveValue(vault);
    await expect(name).toHaveValue('pc-one');

    // Nobody can commit here, and the page says so.
    writeFileSync(path.join(vault, 'ai-vault.json'), '{"ai_vault": 1}');
    git('config', 'user.useConfigOnly', 'true');
    git('config', 'user.email', '');
    git('config', 'core.hooksPath', path.join(vault, 'hooks'));
    mkdirSync(path.join(vault, 'hooks'));
    writeFileSync(path.join(vault, 'hooks', 'pre-commit'), '#!/bin/sh\nexit 1\n', { mode: 0o755 });
    await form.getByRole('button', { name: 'Turn the archive on' }).click();
    await expect(form).toContainText(`Archived in ${vault} as pc-one`);
    await expect(form).toContainText('Without the texts of the messages.');
    await expect(form).toContainText('Not all archived: git commit failed');
    await form.getByRole('button', { name: 'Archive now' }).click();
    await expect(page.locator('#hub-status')).toHaveText('Archiving was asked for.');
    await form.getByRole('button', { name: 'Turn the archive off' }).click();
    await expect(folder).toHaveValue(vault);
  } finally {
    await server.stop();
    rmSync(vault, { recursive: true, force: true });
  }
});

test('an id the hub does not take is refused in the form', async ({ page }) => {
  await open(page);
  await sec(page, 'Participants');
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

test('the role is handed over with a report, or taken away at once', async ({ page }) => {
  await open(page);
  await page.locator('#hub-enabled').check();
  const a = await add(page, 'a');
  await add(page, 'b');
  await give(page, 'a');
  const pick = page.getByLabel('Orchestrator', { exact: true });
  const status = page.locator('#hub-status');
  const pending = page.locator('#hub-handover');

  await pick.selectOption('b');
  await page.getByRole('button', { name: 'Hand over' }).click();
  await expect(status).toHaveText('The handover to b is asked for.');
  await expect(pending).toContainText(/Handover to b since .+: waits for the report of a\./);
  await expect(pick).toHaveValue('a');
  await pick.selectOption('b');
  await expect(page.getByRole('button', { name: 'Hand over' })).toBeDisabled(); // asked for already
  expect(await violations(page)).toEqual([]);

  await page.getByRole('button', { name: 'Cancel the handover' }).click();
  await expect(status).toHaveText('No handover any more.');
  await expect(status).toBeFocused();
  await expect(pending).toHaveCount(0);

  await page.getByRole('button', { name: 'Hand over' }).click();
  await expect(pending).toBeVisible();
  const { term } = await overview();
  const sent = await server.post('/hub/handover', { term, report: EVIL, private: false }, as(a));
  expect(sent.status, sent.text).toBe(200);
  await sec(page, 'Participants');
  await expect(person(page, 'b').getByText('Orchestrator', { exact: true })).toBeVisible(); // without a reload
  await expect(pending).toHaveCount(0);
  await expect(page.locator('#hub-messages li').first()).toContainText('handover');
  await expect(page.locator('#hub-messages .text').first()).toHaveText(EVIL);

  await sec(page, 'Role');
  await pick.selectOption('a');
  await page.getByRole('button', { name: 'Give it at once' }).click();
  await expect(status).toHaveText('a is the orchestrator now.');
  await expect(status).toBeFocused();
});

test('a session asks for another orchestrator, and only the person says yes', async ({ page }) => {
  await open(page);
  await page.locator('#hub-enabled').check();
  const a = await add(page, 'a');
  await add(page, 'b');
  await give(page, 'a');
  const status = page.locator('#hub-status');
  const box = page.locator('#hub-request');
  const ask = async (who, to) => {
    const body = { jsonrpc: '2.0', id: 1, method: 'tools/call', params: { name: 'hub_request_role', arguments: { to } } };
    const res = await server.post('/mcp', body, { ...as(who), 'MCP-Protocol-Version': '2025-11-25' });
    expect(res.json.result.isError, res.text).toBe(false);
  };

  await ask(a, 'b');
  await expect(box).toContainText(/Now: a\. Next: b\. Asked by a, .+\. Only you decide this\./); // without a reload
  expect(await violations(page)).toEqual([]);
  expect((await overview()).handover).toBe(null);
  await box.getByRole('button', { name: 'Yes, hand over the role' }).click();
  await expect(status).toHaveText('The handover to b is asked for.');
  await expect(status).toBeFocused();
  await expect(box).toHaveCount(0);
  await expect(page.locator('#hub-handover')).toBeVisible();

  await page.getByRole('button', { name: 'Cancel the handover' }).click();
  await expect(status).toHaveText('No handover any more.'); // wait for the cancel to land before asking again
  await ask(a, 'b');
  await box.getByRole('button', { name: 'No', exact: true }).click();
  await expect(status).toHaveText('Declined. Nothing changed.');
  await expect(status).toBeFocused();
  await expect(box).toHaveCount(0);
  expect((await overview()).handover).toBe(null);

  await sec(page, 'Settings');
  const chat = page.getByLabel('Confirm a change of the role in the chat too');
  await expect(chat).not.toBeChecked();
  await chat.check();
  await expect.poll(async () => (await overview()).chat_confirm).toBe(true);
});

// --- the accounts ---

const inHours = (hours) => Math.floor(Date.now() / 1000) + hours * 3600;
async function accounts(page) {
  const session = await server.session();
  const send = (method, pathname, body) => request(server.port, { method, pathname, body, headers: session });
  await send('PUT', '/hub', { enabled: true });
  const secrets = {};
  for (const [id, account] of [['one', 'first label'], ['two', '']]) {
    secrets[id] = (await send('POST', '/hub/participants', { id, provider: 'claude', account, private_ok: true })).json.secret;
  }
  const used = (id, five, week) =>
    server.post('/hub/report', { five_hour: { used_percentage: five, resets_at: inHours(2) }, seven_day: { used_percentage: week, resets_at: inHours(70) } }, as(secrets[id]));
  await used('one', 10, 80);
  await used('two', 30, 40);
  await page.goto(await server.dashboardUrl('view=accounts'));
  await expect(page.getByRole('heading', { name: 'Accounts', level: 1 })).toBeVisible();
  return used;
}
const account = (page, id) => page.locator(`#account-list > [data-id="${id}"]`);
const inOrder = (page) => page.locator('#account-list > li').evaluateAll((all) => all.map((one) => one.dataset.id));

test('the accounts stand in the order the strategy gives, and follow what is reported', async ({ page }) => {
  const used = await accounts(page);
  await expect(account(page, 'two').getByText('next', { exact: true })).toBeVisible();
  expect(await inOrder(page)).toEqual(['two', 'one']);
  await expect(account(page, 'one').getByRole('heading')).toHaveText('first label');
  await expect(account(page, 'one').getByRole('meter', { name: '7 days' })).toHaveAttribute('value', '80');
  await expect(account(page, 'one')).toContainText('80 % used, starts anew');

  await page.getByLabel('Strategy').selectOption({ label: 'Fill one up, then the next' });
  expect(await inOrder(page)).toEqual(['two', 'one']); // nothing before it is saved
  await page.getByRole('button', { name: 'Save the strategy' }).click();
  await expect.poll(() => inOrder(page)).toEqual(['one', 'two']);
  await used('one', 100, 80);
  await expect(account(page, 'one')).toContainText(/limit reached, until/);
  await expect.poll(() => inOrder(page)).toEqual(['two', 'one']);
});

test('a rule is set with the keyboard, and is not overwritten while it is typed', async ({ page }) => {
  const used = await accounts(page);
  const one = account(page, 'one');
  await one.locator('summary').focus();
  await page.keyboard.press('Enter');
  const form = page.getByRole('form', { name: 'Rule: first label' });
  await form.getByLabel(/From this many percent/).fill('75');
  await used('two', 31, 41); // the page loads anew meanwhile
  await expect(account(page, 'two')).toContainText('41 % used');
  await expect(form.getByLabel(/From this many percent/)).toHaveValue('75');

  await form.getByRole('button', { name: 'Add a time' }).click();
  await expect(form.getByLabel('Mon')).toBeFocused();
  for (let day = 0; day < 7; day++) {
    await page.keyboard.press('Space'); // none left
    await page.keyboard.press('Tab');
  }
  await form.getByRole('button', { name: 'Save the rule' }).click();
  await expect(form.getByRole('alert')).toHaveText('Pick a day at least.');
  await expect(form.getByLabel('Mon')).toBeFocused();
  await form.getByLabel('Mon').check();
  await form.getByLabel('Tue').check();
  await form.getByLabel('Wed').check();
  await form.getByRole('button', { name: 'Save the rule' }).click();
  await expect(page.locator('#accounts-status')).toHaveText('Saved.');
  await expect(one.locator('summary')).toContainText('Rule: 75 % · Mon–Wed 00:00–00:00');

  await form.getByRole('button', { name: 'Remove time 1' }).click();
  await expect(form.getByRole('button', { name: 'Add a time' })).toBeFocused();
  await form.getByRole('button', { name: 'Save the rule' }).click();
  await expect(one).toContainText('waits until others have caught up'); // 80 % of 75, always in its time
});

test('the strategy and the rules are kept as a preset, applied and deleted', async ({ page }) => {
  await accounts(page);
  const name = page.getByLabel('New name');
  const preset = page.getByRole('combobox', { name: 'Preset' });
  await name.fill('weekdays');
  await page.getByRole('button', { name: 'Save as preset' }).click();
  await expect(preset).toHaveValue('weekdays');
  await expect(name).toHaveValue('');

  await page.getByLabel('Strategy').selectOption({ label: 'Fill one up, then the next' });
  await page.getByRole('button', { name: 'Save the strategy' }).click();
  await expect.poll(() => inOrder(page)).toEqual(['one', 'two']);

  await page.getByRole('button', { name: 'Apply', exact: true }).click();
  await expect.poll(() => inOrder(page)).toEqual(['two', 'one']);
  await expect(page.getByLabel('Strategy')).toHaveValue('most-free-first');
  expect(await violations(page)).toEqual([]);

  await page.getByRole('button', { name: 'Delete', exact: true }).click();
  await expect(preset).toHaveCount(0);
});

for (const scheme of ['light', 'dark']) {
  test(`the accounts: axe and the width of a phone, ${scheme}`, async ({ page }) => {
    await page.emulateMedia({ colorScheme: scheme, reducedMotion: 'reduce' });
    await accounts(page);
    await account(page, 'one').locator('summary').click();
    await page.getByRole('button', { name: 'Add a time' }).click();
    expect(await violations(page)).toEqual([]);
    await page.setViewportSize({ width: 360, height: 800 });
    const { extra, past } = await sideways(page);
    expect(extra, past.join(' ')).toBeLessThanOrEqual(0);
    expect(past).toEqual([]);
    if (process.env.HUB_SHOTS) {
      await page.screenshot({ path: `${process.env.HUB_SHOTS}/acc-phone-${scheme}.png`, fullPage: true });
      await page.setViewportSize({ width: 1100, height: 1150 });
      await page.screenshot({ path: `${process.env.HUB_SHOTS}/acc-${scheme}.png` });
    }
  });
}
