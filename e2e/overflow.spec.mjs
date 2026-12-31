import { expect, test } from './load-guard.mjs';
import { goTo, sideways } from './places.mjs';
import { startServer } from '../tests/helpers/server.mjs';

// text from outside with no break opportunity (a long id, a path) breaks inside its box and does not widen the page,
// and an empty list says so.
test.use({ locale: 'en-US', viewport: { width: 700, height: 800 } });

let server;
test.beforeAll(async () => {
  server = await startServer();
});
test.afterAll(async () => {
  await server?.stop?.();
});

const JOB_ID = '0123456789abcdef';
const LONG = 'x'.repeat(300);

async function mockPage(page, { usageEvents, providers, jobs }) {
  await page.route(/\/events$/, (route) =>
    route.fulfill({ status: 200, contentType: 'text/event-stream', body: '' }));
  await page.route(/\/usage\?/, (route) =>
    route.fulfill({ json: { totals: {}, by_provider: providers, events: usageEvents } }));
  await page.route(/\/jobs$/, (route) => route.fulfill({ json: { jobs } }));
  for (const job of jobs) {
    await page.route(new RegExp(`/jobs/${job.id}$`), (route) => route.fulfill({ json: job }));
  }
}

const JOB = {
  id: JOB_ID, title: LONG, source: LONG, kind: 'plan', status: 'needs_confirmation', task_id: LONG, area: LONG,
  markdown: 'm', model: LONG, output: '', runner: 'model', private: true,
};
const FILLED = {
  providers: { [LONG]: { requests: 1, prompt_tokens: 2, completion_tokens: 3, cost_usd: 0.1 } },
  usageEvents: [{ ts: '2026-11-22T10:00:00Z', ok: true, provider: LONG, model: LONG, stream: false,
                  prompt_tokens: 1, completion_tokens: 2, duration_ms: 5, source: LONG }],
  jobs: [JOB],
};
const EMPTY = { providers: {}, usageEvents: [], jobs: [] };

async function fits(page, what) {
  const { extra, past } = await sideways(page);
  expect(extra, `${what}: ${past.join(' ')}`).toBeLessThanOrEqual(0);
  expect(past, what).toEqual([]);
}

for (const width of [1280, 700, 360]) {
  test(`long unbreakable text stays inside the page, ${width} px`, async ({ page }) => {
    await page.setViewportSize({ width, height: 800 });
    await mockPage(page, FILLED);
    await page.goto(await server.dashboardUrl(`job=${JOB_ID}`));
    await expect(page.locator('#job-confirm-text')).toContainText(LONG);
    await fits(page, 'job');
    if (width === 1280) {
      for (const box of ['#job-meta', '#job-confirm-text', `ul.work [data-id="${JOB_ID}"]`]) {
        expect(await page.locator(box).evaluate((el) => el.scrollWidth - el.clientWidth), box).toBeLessThanOrEqual(0);
      }
    }
    await goTo(page, 'view=usage');
    await expect(page.locator('#usage-by-provider tbody th')).toHaveText(LONG);
    await fits(page, 'usage');
    await goTo(page, 'view=events');
    await expect(page.locator('#usage-events .usage-event')).toHaveCount(1);
    await fits(page, 'events');
  });
}

test('the empty page does not scroll sideways on a phone', async ({ page }) => {
  await page.setViewportSize({ width: 360, height: 800 });
  await mockPage(page, EMPTY);
  await page.goto(await server.dashboardUrl());
  for (const place of ['view=ask', 'entry=new', 'view=usage', 'view=events', 'view=hub', 'view=accounts', 'view=system']) {
    await goTo(page, place);
    await page.waitForTimeout(100);
    await fits(page, place);
  }
});

test('a failed job status with a long error stays inside its box', async ({ page }) => {
  await mockPage(page, { ...EMPTY, jobs: [{ ...JOB, title: 'T', status: 'failed', error: LONG }] });
  await page.goto(await server.dashboardUrl(`job=${JOB_ID}`));
  await expect(page.locator('#job-status')).toContainText(LONG);
  expect(await page.locator('#job-status').evaluate((el) => el.scrollWidth - el.clientWidth)).toBeLessThanOrEqual(0);
  await fits(page, 'job');
});

test('an empty usage list says so', async ({ page }) => {
  await mockPage(page, EMPTY);
  await page.goto(await server.dashboardUrl('view=events'));
  await expect(page.locator('#usage-events tbody')).toHaveText('No events in the chosen period.');
});
