import AxeBuilder from '@axe-core/playwright';
import { expect, test } from './load-guard.mjs';
import { startServer } from '../tests/helpers/server.mjs';

// The x in the choice of the provider (the usage panel): it shows only while a provider is chosen, a click or Delete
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
  await page.goto(await server.dashboardUrl());
  await expect(page.locator('#backends-status')).not.toHaveText(/lädt/);
  const choice = page.getByRole('combobox', { name: 'Provider' });
  const clear = page.getByRole('button', { name: 'Auswahl Provider entfernen' });
  await expect(clear).toBeHidden();

  // A fresh server has no usage yet, so no provider to choose: one is put in, as the panel would after a call.
  // eslint-disable-next-line no-undef
  await page.evaluate(() => renderProviderSelect({ anthropic: {} }));
  const asked = [];
  page.on('request', (r) => {
    if (new URL(r.url()).pathname === '/usage') asked.push(new URL(r.url()).searchParams.get('provider'));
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

test('a long list of events is reached and scrolled by the keyboard', async ({ page }) => {
  const events = Array.from({ length: 40 }, (_, i) => ({
    ts: '2026-12-24T10:00:00Z', ok: true, provider: 'ollama', model: `m${i}`, prompt_tokens: 1, completion_tokens: 2,
    duration_ms: 3, source: 'ask',
  }));
  await page.route(/\/usage(\?|$)/, async (route) => {
    const response = await route.fetch();
    await route.fulfill({ response, json: { ...(await response.json()), events } });
  });
  await page.goto(await server.dashboardUrl());
  const list = page.getByRole('group', { name: 'Letzte Ereignisse' });
  await expect(list.locator('.usage-event')).toHaveCount(40);
  const { violations } = await new AxeBuilder({ page }).include('#usage-events').analyze();
  expect(violations.map((v) => v.id)).toEqual([]);
  // The attribute itself: this Chrome lets the keyboard into a scroll area without it, other browsers do not.
  await expect(list).toHaveAttribute('tabindex', '0');
  await list.focus();
  await page.keyboard.press('End');
  await expect.poll(() => list.evaluate((node) => node.scrollTop)).toBeGreaterThan(0);
});
