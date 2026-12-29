import { expect, test } from './load-guard.mjs';
import { goTo } from './places.mjs';
import { startServer } from '../tests/helpers/server.mjs';

// figures that change or stand in a column use tabular digits; headings wrap balanced.
test.use({ locale: 'en-US' });

let server;
test.beforeAll(async () => {
  server = await startServer();
});
test.afterAll(async () => {
  await server?.stop?.();
});

test('figures are tabular, headings balanced', async ({ page }) => {
  await page.route(/\/events$/, (route) =>
    route.fulfill({ status: 200, contentType: 'text/event-stream', body: '' }));
  await page.route(/\/usage\?/, (route) =>
    route.fulfill({
      json: {
        totals: { requests: 3 }, by_provider: { openai: { requests: 1, prompt_tokens: 2, completion_tokens: 3, cost_usd: 0.1 } },
        events: [{ ts: '2026-11-22T10:00:00Z', ok: true, provider: 'openai', model: 'gpt-4o', stream: false,
                   prompt_tokens: 1234, completion_tokens: 2, duration_ms: 56, source: 'cli' }],
      },
    }));
  const tabular = async (selector, count) => {
    const values = await page.locator(selector).evaluateAll((els) => els.map((el) => getComputedStyle(el).fontVariantNumeric));
    expect(values.length, selector).toBe(count);
    for (const value of values) expect(value, selector).toContain('tabular-nums');
  };
  const balanced = async () => {
    const values = await page.locator('main :is(h1, h2)').evaluateAll((els) => els.map((el) => getComputedStyle(el).textWrapStyle));
    expect(values.length).toBeGreaterThan(0);
    for (const value of values) expect(value).toBe('balance');
  };
  await page.goto(await server.dashboardUrl('view=usage'));
  await expect(page.locator('#usage-total')).toBeVisible();
  await tabular('#usage-by-provider td.num', 8);
  await balanced();
  await goTo(page, 'view=events');
  await expect(page.locator('#usage-events .usage-event')).toHaveCount(1);
  await tabular('.usage-event :is(.time, .num)', 3);
  await goTo(page, 'view=system');
  await balanced();
});
