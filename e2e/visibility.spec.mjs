import { mkdtempSync, rmSync } from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { expect, guardPages, test } from './load-guard.mjs';
import { countPerLoad } from './per-load.mjs';
import { goTo, status } from './places.mjs';
import { freePort, startServer } from '../tests/helpers/server.mjs';

// the poll of a running job (700 ms) and the reconnect of the event stream (3 s) rest while the tab is hidden and
// catch up once when it is shown again.
test.use({ locale: 'en-US' });

let server;
test.beforeAll(async () => {
  server = await startServer();
});
test.afterAll(async () => {
  await server?.stop?.();
});

const JOB_ID = '0123456789abcdef';

async function setHidden(page, hidden) {
  await page.evaluate((value) => {
    Object.defineProperty(document, 'hidden', { configurable: true, get: () => value });
    document.dispatchEvent(new Event('visibilitychange'));
  }, hidden);
}

test('a page nobody touches asks for nothing, in every view', async ({ page }) => {
  const { json: job } = await server.post('/jobs', {
    source: 'tasks-desktop', task_id: 'demo/one', title: 'One', markdown: 'text\n', area: 'demo', vault: 'E:/repos/tasks-vault', mode: 'prefill',
  });
  const { json: entry } = await server.post('/schedule', { name: 'Overview', prompt: 'What is up?', model: 'llama3.1:8b' }, await server.session());
  await page.goto(await server.dashboardUrl());
  await expect(status(page, 'connection')).toContainText('Connected');
  const asked = [];
  page.on('request', (request) => asked.push(new URL(request.url()).pathname));
  for (const place of [`job=${job.job_id}`, `entry=${entry.id}`, 'view=usage', 'view=events', 'view=system', 'view=ask']) {
    await goTo(page, place);
    await page.waitForTimeout(700);
    asked.length = 0;
    await page.waitForTimeout(900);
    expect(asked, place).toEqual([]);
  }
});

test('a filter of the usage asks once', async ({ page }) => {
  await page.goto(await server.dashboardUrl('view=usage'));
  await expect(page.locator('#usage-status')).toContainText('Metadata only');
  await page.waitForTimeout(300);
  const asked = [];
  page.on('request', (request) => asked.push(new URL(request.url()).pathname));
  await page.locator('#usage-range').selectOption('24h');
  await page.waitForTimeout(600);
  expect(asked).toEqual(['/usage']);
});

test('a hidden tab does not poll a running job and reads it once when shown again', async ({ page }) => {
  const reads = countPerLoad(page);
  const job = {
    id: JOB_ID, title: 'T', source: 'tasks-desktop', kind: 'plan', status: 'running', task_id: 'x/y', area: 'x',
    markdown: 'm', model: '', output: '', runner: 'model', private: false,
  };
  await page.route(/\/jobs$/, (route) => route.fulfill({ json: { jobs: [job] } }));
  await page.route(new RegExp(`/jobs/${JOB_ID}$`), (route) => {
    reads.add();
    return route.fulfill({ json: job });
  });
  await page.route(/\/events$/, (route) => route.fulfill({ status: 200, contentType: 'text/event-stream', body: '' }));
  await page.goto((await server.dashboardUrl()).replace(/#.*/, '') + `#job=${JOB_ID}`);
  await expect.poll(reads.value).toBeGreaterThan(1); // polling while visible

  await setHidden(page, true);
  await page.waitForTimeout(1000); // a timer already pending may fire once and park itself
  const whileHidden = reads.value();
  await page.waitForTimeout(2500);
  expect(reads.value()).toBe(whileHidden);

  await setHidden(page, false);
  await expect.poll(reads.value).toBeGreaterThan(whileHidden);
});

// The pages of Playwright count as seen whatever their window does, so this one is opened past it, at Chrome itself. The
// other tests here say what a tab does that is hidden; this one, that a minimized window is the same to it.
test('a minimized window is a hidden tab', async ({ playwright }) => {
  const configDir = mkdtempSync(path.join(os.tmpdir(), 'ai-desktop-minimized-'));
  const port = await freePort();
  let own;
  const browser = await playwright.chromium.launch({ channel: 'chrome', args: [`--remote-debugging-port=${port}`] });
  let socket;
  try {
    own = await startServer({ configDir });
    const target = await (await fetch(`http://127.0.0.1:${port}/json/new?${encodeURIComponent(await own.dashboardUrl())}`, { method: 'PUT' })).json();
    socket = new WebSocket(target.webSocketDebuggerUrl);
    await new Promise((resolve, reject) => {
      socket.onopen = resolve;
      socket.onerror = () => reject(new Error('no connection to the page'));
    });
    let last = 0;
    let asked = 0;
    const waiting = new Map();
    socket.onmessage = ({ data }) => {
      const message = JSON.parse(data);
      if (message.method === 'Network.requestWillBeSent' && message.params.request.url.endsWith('/events')) asked += 1;
      waiting.get(message.id)?.(message);
    };
    const send = async (method, params = {}) => {
      const answer = new Promise((resolve) => waiting.set(++last, resolve));
      socket.send(JSON.stringify({ id: last, method, params }));
      const { result, error } = await answer;
      if (error) throw new Error(`${method}: ${error.message}`);
      return result;
    };
    const read = async (expression) => (await send('Runtime.evaluate', { expression, returnByValue: true })).result.value;
    const { windowId } = await send('Browser.getWindowForTarget');
    const setWindow = (windowState) => send('Browser.setWindowBounds', { windowId, bounds: { windowState } });
    await send('Network.enable');
    await expect.poll(() => read('/\\b(Connected|Verbunden)\\b/.test(document.body?.innerText)')).toBe(true);
    expect(await read('document.hidden')).toBe(false);

    await setWindow('minimized');
    await expect.poll(() => read('document.hidden')).toBe(true);
    // Its stream of events ends: a page that is seen asks for it again every 3 s.
    await own.stop({ hard: true });
    own = await startServer({ configDir, port: own.port });
    asked = 0;
    await new Promise((resolve) => setTimeout(resolve, 3600));
    expect(asked).toBe(0);

    await setWindow('normal');
    await expect.poll(() => read('document.hidden')).toBe(false);
    await expect.poll(() => asked).toBe(1);
  } finally {
    socket?.close();
    await browser.close();
    await own?.stop();
    rmSync(configDir, { recursive: true, force: true });
  }
});

/** The page connects once, not again while it is hidden, and once when it is shown again. */
async function expectOneConnectPerShow(page) {
  const connects = countPerLoad(page);
  await page.route(/\/events$/, (route) => {
    connects.add();
    return route.fulfill({ status: 500, body: 'no' });
  });
  await page.goto(await server.dashboardUrl());
  await expect.poll(connects.value).toBe(1);

  await setHidden(page, true);
  await page.waitForTimeout(3600); // longer than the 3 s beat
  expect(connects.value()).toBe(1);

  await setHidden(page, false);
  await expect.poll(connects.value).toBe(2);
}

test('a hidden tab does not reconnect the event stream and connects once when shown again', async ({ page }) => {
  await expectOneConnectPerShow(page);
});

test('the same holds on a page that was loaded again because the machine lost a file of it', async ({ browser }) => {
  // The faults of the machine cannot be made on purpose (load-guard.spec.mjs): another one stands in for them.
  const context = await browser.newContext({ locale: 'en-US' });
  const check = guardPages(context, ['net::ERR_CONNECTION_FAILED']);
  const page = await context.newPage();
  let loads = 0;
  await page.route(/\/style\.css$/, (route) => {
    loads += 1;
    return loads <= 2 ? route.abort('connectionfailed') : route.continue();
  });
  await expectOneConnectPerShow(page);
  expect(loads).toBe(3);
  check();
  await context.close();
});

// A token lasts as long as the server that gave it (docs/JOBS.md, "Threat model"): after a restart the page is not
// connected again by itself, it says so, and a new ticket in its address logs it in.
test('a server restarted behind a hidden tab is asked once when the tab is shown, and a new ticket connects', async ({ page }) => {
  // Its own server, because it is stopped. The same config directory and port both times, as on the person's machine.
  const configDir = mkdtempSync(path.join(os.tmpdir(), 'ai-desktop-restart-'));
  let own;
  try {
    own = await startServer({ configDir });
    const { port } = own;
    await page.goto(await own.dashboardUrl());
    await expect(status(page, 'connection')).toContainText('Connected');
    await page.waitForTimeout(700); // what the page reads once it is connected

    await setHidden(page, true);
    const asked = [];
    page.on('request', (request) => asked.push(new URL(request.url()).pathname));
    await own.stop({ hard: true });
    await expect(status(page, 'connection')).toContainText('Disconnected');
    own = await startServer({ configDir, port });
    await page.waitForTimeout(3600); // longer than the 3 s beat, with a server there to answer
    expect(asked).toEqual([]);

    // Only the event stream is counted: other parts of the page read their own state again when it is shown.
    const connects = () => asked.filter((one) => one === '/events').length;
    await setHidden(page, false);
    await expect(page.locator('#login-banner')).toContainText('Not logged in');
    await expect(status(page, 'connection')).toContainText('Disconnected');
    expect(connects()).toBe(1); // the next beat is 3 s away

    // The new ticket arrives in the tab that is open: only the part behind # changes, so it is the page that loads
    // itself again (ui/src/lib/session.svelte.ts), not the test.
    const loadedAgain = page.waitForEvent('load');
    await goTo(page, new URL(await own.dashboardUrl()).hash);
    await loadedAgain;
    await expect(status(page, 'connection')).toContainText('Connected');
    await expect(page.locator('#login-banner')).toBeHidden();
    expect(asked).toContain('/session');
  } finally {
    await own?.stop();
    rmSync(configDir, { recursive: true, force: true });
  }
});
