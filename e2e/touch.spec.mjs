import { expect, test } from './load-guard.mjs';
import { goTo, openOptions, row, status } from './places.mjs';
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

async function openJob(page) {
  const { json } = await server.post('/jobs', {
    source: 'tasks-desktop', task_id: 'demo/one', title: 'One', markdown: 'text\n', area: 'demo',
    vault: 'E:/repos/tasks-vault', mode: 'prefill',
  });
  await goTo(page, `job=${json.job_id}`);
  await expect(page.locator('#job-markdown')).toBeVisible();
}

/** Fields under 1rem and targets under 24 px, of what is seen now. */
const small = (page) => page.evaluate(() => {
  const root = parseFloat(getComputedStyle(document.documentElement).fontSize);
  const shown = (el) => el.getClientRects().length > 0 && !el.closest('.sr-only');
  const text = 'textarea, select, input:not([type=checkbox]):not([type=radio]):not([type=hidden])';
  const name = (el) => el.id || el.getAttribute('aria-label') || el.textContent.trim().slice(0, 20);
  return [
    ...[...document.querySelectorAll(text)].filter((el) => shown(el) && parseFloat(getComputedStyle(el).fontSize) < root).map(name),
    ...[...document.querySelectorAll('button, summary, [role=tab], ul.work a, ' + text)].filter(shown)
      .map((el) => [name(el), el.getBoundingClientRect()])
      .filter(([, r]) => Math.min(r.width, r.height) < 24)
      .map(([n, r]) => `${n} ${Math.round(r.width)}x${Math.round(r.height)}`),
  ];
});

test('on a touch screen every field is 1rem and every target 24 px, in every view', async ({ page }) => {
  await page.goto(await server.dashboardUrl());
  expect(await page.evaluate(() => matchMedia('(pointer: coarse)').matches)).toBe(true);
  await expect(status(page, 'connection')).toContainText('Connected');
  expect(await small(page)).toEqual([]);
  await openJob(page);
  expect(await small(page)).toEqual([]);
  for (const place of ['entry=new', 'view=usage', 'view=events', 'view=system']) {
    await goTo(page, place);
    await page.waitForTimeout(200);
    expect(await small(page), place).toEqual([]);
  }
  await openOptions(page, 'Jobs');
  expect(await small(page)).toEqual([]);
});

test('a tap opens the list of the work and chooses a job, which closes it again', async ({ page }) => {
  await page.goto(await server.dashboardUrl());
  await openJob(page);
  const id = await page.evaluate(() => location.hash.slice('#job='.length));
  await page.getByRole('tab', { name: 'New question' }).tap();
  await expect(page.locator('#ask-prompt')).toBeVisible();
  await expect(row(page, id)).toBeHidden();
  await page.locator('[data-surface="tabs"] button').first().tap();
  await row(page, id).tap();
  await expect(page.locator('#job-markdown')).toHaveValue('text\n');
  await expect(row(page, id)).toBeHidden();
});

test('a tap clears the provider choice', async ({ page }) => {
  await page.route(/\/usage\?/, (route) =>
    route.fulfill({ json: { totals: {}, by_provider: { openai: { requests: 1 } }, events: [] } }));
  await page.goto(await server.dashboardUrl('view=usage'));
  await page.locator('[data-surface="tabs"] button').first().tap();
  await page.locator('#usage-provider').selectOption('openai');
  const clear = page.getByRole('button', { name: 'Clear the provider' });
  await clear.tap();
  await expect(clear).toBeHidden();
  expect(await page.locator('#usage-provider').inputValue()).toBe('');
});
