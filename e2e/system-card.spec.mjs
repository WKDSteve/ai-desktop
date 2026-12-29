import { expect, test } from './load-guard.mjs';
import { goTo, status, violations } from './places.mjs';
import { startServer } from '../tests/helpers/server.mjs';

// The status bar and the view "System" show only what the page has checked: the event stream and the backends of
// /health. A mark is green only after its check passed: busy while it runs, red when it failed, and the words say it too.
test.use({ locale: 'en-US' });

let server;
test.beforeAll(async () => {
  server = await startServer();
});
test.afterAll(async () => {
  await server?.stop?.();
});

const mark = (page, id, tone) => status(page, id).locator(`.kit-status-tone.${tone}`);
const backend = (page, id) => page.locator(`#backends-list [data-backend="${id}"]`);

test('the marks turn green once their check passed, and the backends stand in a popover', async ({ page }) => {
  await page.goto(await server.dashboardUrl());
  await expect(status(page, 'connection')).toContainText('Connected');
  await expect(mark(page, 'connection', 'ok')).toHaveCount(1);
  await expect(status(page, 'backends')).toContainText('1 ready');
  await expect(mark(page, 'backends', 'ok')).toHaveCount(1);
  await status(page, 'backends').getByRole('button').click();
  await expect(page.getByText('OpenAI: no key stored')).toBeVisible();
});

for (const colorScheme of ['light', 'dark']) {
  test(`a mark is not green before or without its check (${colorScheme})`, async ({ page }) => {
    await page.emulateMedia({ colorScheme });
    // /health and /events never answer: both checks are still running.
    await page.route('**/health', () => {});
    await page.route('**/events', () => {});
    await page.goto(await server.dashboardUrl('view=system'));
    await expect(mark(page, 'connection', 'busy')).toHaveCount(1);
    await expect(mark(page, 'backends', 'busy')).toHaveCount(1);
    expect(await violations(page)).toEqual([]);
  });
}

test('a failed check turns its mark red and says so', async ({ page }) => {
  await page.route('**/health', (route) => route.abort());
  await page.route('**/events', (route) => route.abort());
  await page.goto(await server.dashboardUrl('view=system'));
  await expect(mark(page, 'backends', 'error')).toHaveCount(1);
  await expect(status(page, 'backends')).toContainText('not reachable');
  await expect(mark(page, 'connection', 'error')).toHaveCount(1);
  await expect(page.locator('#system')).toContainText('not reachable');
});

for (const colorScheme of ['light', 'dark']) {
  test(`a backend whose listing failed shows a warning and the reason (${colorScheme})`, async ({ page }) => {
    // The key is present (/health), the provider rejected it when the models were listed: the 401 a stale key in the
    // credential store gave on 2026-11-18, the same text the server keeps (with the key part already replaced).
    await page.emulateMedia({ colorScheme });
    await page.route('**/health', (route) => route.fulfill({ json: {
      status: 'ready', backends: { ollama: true, openai: true, anthropic: true, gemini: false },
      catalog_errors: {
        anthropic: 'anthropic: HTTP 401: invalid x-api-key',
        openai: 'openai: HTTP 500: a server error',
      },
    } }));
    await page.goto(await server.dashboardUrl('view=system'));
    await expect(status(page, 'backends')).toContainText('1 ready, 2 with an error');
    await expect(mark(page, 'backends', 'warn')).toHaveCount(1);
    await expect(backend(page, 'anthropic')).toContainText('key rejected (invalid or revoked)');
    await expect(backend(page, 'openai')).toContainText('HTTP 500: a server error');
    await expect(backend(page, 'gemini')).toContainText('no key stored');
    await expect(backend(page, 'ollama')).toContainText('ready');
    expect(await violations(page)).toEqual([]);
  });
}

test('the model list replaces what /health had cached: a fixed key clears the warning, a new failure shows', async ({ page }) => {
  await page.route('**/health', (route) => route.fulfill({ json: {
    status: 'ready', backends: { ollama: true, openai: false, anthropic: true, gemini: false },
    catalog_errors: { anthropic: 'anthropic: HTTP 401: invalid x-api-key' },
  } }));
  await page.route('**/models', (route) => route.fulfill({ json: {
    default: 'llama3.1:8b', models: [{ id: 'claude-fable-5-2', category: 'cloud', provider: 'anthropic', available: true }],
    errors: { ollama: 'ollama: Could not establish connection' },
  } }));
  await page.goto(await server.dashboardUrl());
  await expect(status(page, 'backends')).toContainText('1 with an error');
  await page.locator('#ask-model').focus();
  await expect(page.locator('#ask-model-errors')).toHaveText('Model list incomplete: Ollama: Could not establish connection');
  await goTo(page, 'view=system');
  await expect(backend(page, 'anthropic')).toContainText('ready');
  await expect(backend(page, 'ollama')).toContainText('Could not establish connection');
});
