import AxeBuilder from '@axe-core/playwright';
import { expect, test } from './load-guard.mjs';
import { startServer } from '../tests/helpers/server.mjs';

// The x in the choice of the provider (the filters of the usage): it shows only while a provider is chosen, a click or Delete
// takes the choice away, the focus goes back to the choice, and the usage is asked again without a provider.
// The texts below are the German ones: the browser asks for German.
test.use({ locale: 'de-DE' });

let server;
test.beforeAll(async () => {
  server = await startServer();
});
test.afterAll(async () => {
  await server?.stop?.();
});

test('the x in the choice of the provider takes the choice away in one click', async ({ page }) => {
  // A fresh server has no usage yet, so no provider to choose: one is put in.
  await page.route(/\/usage\?/, (route) => route.fulfill({ json: { totals: {}, by_provider: { anthropic: {} }, events: [] } }));
  await page.goto(await server.dashboardUrl('view=usage'));
  await expect(page.locator('#usage-provider option')).toHaveCount(2);
  const choice = page.getByRole('combobox', { name: 'Provider' });
  const clear = page.getByRole('button', { name: 'Auswahl Provider entfernen' });
  await expect(clear).toBeHidden();

  const asked = [];
  page.on('request', (r) => {
    if (new URL(r.url()).pathname === '/usage' && new URL(r.url()).searchParams.get('limit') !== '1') asked.push(new URL(r.url()).searchParams.get('provider'));
  });
  await choice.selectOption('anthropic');
  await expect(clear).toBeVisible();
  await expect.poll(() => asked.at(-1)).toBe('anthropic');

  await clear.click();
  await expect(choice).toHaveValue('');
  await expect(choice).toBeFocused();
  await expect(clear).toBeHidden();
  await expect.poll(() => asked.at(-1)).toBeNull();

  // The keyboard: Delete in the choice does the same.
  await choice.selectOption('anthropic');
  await choice.focus();
  await page.keyboard.press('Delete');
  await expect(choice).toHaveValue('');
  await expect(clear).toBeHidden();
});

test('a table wider than its place is reached and scrolled by the keyboard', async ({ page }) => {
  const events = Array.from({ length: 40 }, (_, i) => ({
    ts: '2026-12-24T10:00:00Z', ok: true, provider: 'ollama', model: `m${i}`, prompt_tokens: 1, completion_tokens: 2,
    duration_ms: 3, source: 'ask',
  }));
  await page.route(/\/usage(\?|$)/, async (route) => {
    const response = await route.fetch();
    await route.fulfill({ response, json: { ...(await response.json()), events } });
  });
  await page.setViewportSize({ width: 390, height: 800 });
  await page.goto(await server.dashboardUrl('view=events'));
  const list = page.getByRole('group', { name: 'Ereignisse' });
  await expect(list.locator('.usage-event')).toHaveCount(40);
  const { violations } = await new AxeBuilder({ page }).include('#usage-events').analyze();
  expect(violations.map((v) => v.id)).toEqual([]);
  // The attribute itself: this Chrome lets the keyboard into a scroll area without it, other browsers do not.
  await expect(list).toHaveAttribute('tabindex', '0');
  await list.focus();
  await page.keyboard.press('ArrowRight');
  await expect.poll(() => list.evaluate((node) => node.scrollLeft)).toBeGreaterThan(0);
});
