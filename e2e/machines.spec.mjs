import { expect, test } from './load-guard.mjs';
import { startServer } from '../tests/helpers/server.mjs';

// The "Machines" tile (GET /machines, read-only): what each machine's line says. Only a machine that answers is
// "idle"; an asleep, offline or unknown one without work says nothing; "busy" is said in the page's language; a
// missing green count shows only the runs; a 404 (no testing.nvim) leaves no tile at all.
test.use({ locale: 'de-DE' });

let server;
test.beforeAll(async () => {
  server = await startServer();
});
test.afterAll(async () => {
  await server?.stop?.();
});

const MACHINES = [
  { id: 'a', label: 'a', state: 'online' },
  { id: 'b', label: 'b', state: 'asleep' },
  { id: 'c', label: 'c', state: 'offline' },
  { id: 'd', label: 'd', state: 'unknown' },
  { id: 'e', label: 'e', state: 'online', current: { what: 'busy', repo: '' }, stats: { runs_7d: 2 } },
  { id: 'f', label: 'f', state: 'online', current: { what: 'ci commit', repo: 'x.nvim' }, stats: { runs_7d: 12, green_7d: 11 } },
];

test('each machine says what it does, and only an answering one is idle', async ({ page }) => {
  await page.route(/\/machines$/, (route) => route.fulfill({ json: { machines: MACHINES } }));
  await page.goto(await server.dashboardUrl());
  const rows = page.locator('#machines-list li');
  await expect(rows).toHaveCount(6);
  const text = (i) => rows.nth(i).evaluate((li) => [...li.children].map((c) => c.textContent).join(' '));
  await expect.poll(() => text(0)).toBe('online a frei');
  expect(await text(1)).not.toContain('frei');
  expect(await text(2)).not.toContain('frei');
  expect(await text(3)).not.toContain('frei');
  expect(await text(1)).toBe('schläft b –');
  expect(await text(4)).toBe('online e belegt 2 Läufe in 7 Tagen');
  expect(await text(5)).toBe('online f ci commit · x.nvim 12 Läufe in 7 Tagen, 11 grün');
});

test('no testing.nvim: no tile', async ({ page }) => {
  await page.route(/\/machines$/, (route) => route.fulfill({ status: 404, json: { error: { message: 'none' } } }));
  await page.goto(await server.dashboardUrl());
  await expect(page.locator('#backends-status')).not.toHaveText(/lädt/);
  await expect(page.locator('#machines-card')).toBeHidden();
});
