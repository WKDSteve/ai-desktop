import { expect, test } from './load-guard.mjs';
import { startServer } from '../tests/helpers/server.mjs';

// The dashboard on a touch phone (390 x 844, `(pointer: coarse)`), asked of the real binary: the fields are 1rem (no
// zoom of a phone's browser at the focus), the targets keep their 24 px (WCAG 2.5.8, as target-size.spec.mjs for the
// mouse) and are hit by a tap, not only by a click. iOS Safari itself, the thumb and the keyboard stay a hand run.
test.use({ locale: 'en-US', hasTouch: true, isMobile: true, viewport: { width: 390, height: 844 } });

let server;
test.beforeAll(async () => {
  server = await startServer();
});
test.afterAll(async () => {
  await server?.stop?.();
});

const side = (box) => Math.min(box.width, box.height);

test('on a touch screen every field is 1rem and every visible button is 24 px', async ({ page }) => {
  await page.goto(await server.dashboardUrl());
  expect(await page.evaluate(() => matchMedia('(pointer: coarse)').matches)).toBe(true);
  await page.locator('#job-detail').evaluate((el) => (el.hidden = false));
  await page.locator('#job-settings').evaluate((el) => (el.open = true));
  const fields = await page.evaluate(() => {
    const root = parseFloat(getComputedStyle(document.documentElement).fontSize);
    return [...document.querySelectorAll('textarea, select, input:not([type=checkbox]):not([type=radio]):not([type=hidden])')]
      .map((el) => ({ id: el.id, rem: parseFloat(getComputedStyle(el).fontSize) / root }));
  });
  expect(fields.length).toBeGreaterThan(5);
  for (const { id, rem } of fields) expect(rem, `#${id}`).toBeGreaterThanOrEqual(1);

  const small = await page.evaluate(() =>
    [...document.querySelectorAll('button, summary, select, input:not([type=hidden]):not([type=checkbox]):not([type=radio])')]
      .filter((el) => el.getClientRects().length > 0)
      .map((el) => [el.id || el.textContent.trim().slice(0, 20), el.getBoundingClientRect()])
      .filter(([, r]) => Math.min(r.width, r.height) < 24)
      .map(([n, r]) => `${n} ${Math.round(r.width)}x${Math.round(r.height)}`));
  expect(small).toEqual([]);
});

test('a tap opens the job settings and clears the provider choice', async ({ page }) => {
  await page.route(/\/usage\?/, (route) =>
    route.fulfill({ json: { totals: {}, by_provider: { openai: { requests: 1 } }, events: [] } }));
  await page.goto(await server.dashboardUrl());
  const settings = page.locator('#job-settings');
  expect(await settings.evaluate((el) => el.open)).toBe(false);
  const summary = page.locator('#job-settings summary');
  expect(side(await summary.boundingBox())).toBeGreaterThanOrEqual(24);
  await summary.tap();
  expect(await settings.evaluate((el) => el.open)).toBe(true);
  await summary.tap();
  expect(await settings.evaluate((el) => el.open)).toBe(false);

  await expect(page.locator('#usage-provider option[value="openai"]')).toHaveCount(1);
  await page.locator('#usage-provider').selectOption('openai');
  const clear = page.locator('#usage-provider-clear');
  await expect(clear).toBeVisible();
  expect(side(await clear.boundingBox())).toBeGreaterThanOrEqual(24);
  await clear.tap();
  await expect(clear).toBeHidden();
  expect(await page.locator('#usage-provider').inputValue()).toBe('');
});
