import { expect, test } from './load-guard.mjs';
import { goTo } from './places.mjs';
import { startServer } from '../tests/helpers/server.mjs';

// names, identifiers and paths carry translate="no" (effective value, so a marked parent counts), the words
// around them stay translatable.
test.use({ locale: 'en-US' });

let server;
test.beforeAll(async () => {
  server = await startServer();
});
test.afterAll(async () => {
  await server?.stop?.();
});

const JOB_ID = '0123456789abcdef';

// The effective translate value of the innermost element whose own text is exactly `text`.
function translateOf(page, text, selector = '*') {
  return page.evaluate(
    ([wanted, scope]) => {
      const hits = [...document.querySelectorAll(scope)].filter(
        (el) => el.childElementCount === 0 && el.textContent.trim() === wanted,
      );
      return hits.map((el) => el.translate);
    },
    [text, selector],
  );
}

test('names, identifiers and paths are marked translate=no, the words around them are not', async ({ page }) => {
  const job = {
    id: JOB_ID, title: 'Plan it', source: 'tasks-desktop', kind: 'plan', status: 'running', task_id: 'ai-desktop/a-task',
    area: 'ai-desktop', markdown: 'm', model: 'gpt-4o', output: '', runner: 'model', private: false,
  };
  await page.route(/\/health$/, (route) =>
    route.fulfill({ json: { backends: { ollama: true, openai: true, anthropic: false, gemini: false } } }));
  await page.route(/\/jobs$/, (route) => route.fulfill({ json: { jobs: [job] } }));
  await page.route(new RegExp(`/jobs/${JOB_ID}$`), (route) => route.fulfill({ json: job }));
  await page.route(/\/events$/, (route) => route.fulfill({ status: 200, contentType: 'text/event-stream', body: '' }));
  await page.route(/\/usage\?/, (route) =>
    route.fulfill({
      json: {
        totals: {}, by_provider: { openai: { requests: 1, prompt_tokens: 2, completion_tokens: 3, cost_usd: 0.1 } },
        events: [{ ts: '2026-11-22T10:00:00Z', ok: true, provider: 'openai', model: 'gpt-4o-mini', stream: false,
                   prompt_tokens: 1, completion_tokens: 2, duration_ms: 5, source: 'ai-nvim' }],
      },
    }));
  await page.goto(await server.dashboardUrl(`job=${JOB_ID}`));
  await expect(page.locator('#job-meta')).toContainText('ai-desktop/a-task');
  for (const text of ['ai-desktop/a-task', 'ai-desktop', 'tasks-desktop', 'plan']) {
    expect(await translateOf(page, text, '#job-meta *'), text).toEqual([false]);
  }
  expect(await translateOf(page, 'gpt-4o', '#job-runner *')).toEqual([false]);
  expect(await translateOf(page, 'tasks-desktop', 'ul.work *')).toEqual([false]);
  // the words around stay translatable
  expect(await page.locator('#job-meta').evaluate((el) => el.translate)).toBe(true);
  expect(await translateOf(page, 'Text of the job')).toEqual([true]);

  // the name of the app in the header (the <title> has no such attribute), the words next to it stay translatable
  expect(await page.locator('#app-title').evaluate((el) => el.translate)).toBe(true);
  expect(await page.locator('#app-title > span').evaluateAll((els) => els.map((el) => [el.textContent, el.translate])))
    .toEqual([['ai', false]]);

  // the hint of the model field is made of the names of models and providers
  await goTo(page, 'view=ask');
  expect(await page.getByText(/^The start of the name picks the backend/).evaluate((el) => el.translate)).toBe(false);

  await goTo(page, 'view=system');
  for (const text of ['Ollama', 'OpenAI', 'Anthropic', 'Gemini']) {
    expect(await translateOf(page, text, '#backends-list *'), text).toEqual([false]);
  }

  await goTo(page, 'view=usage');
  await expect(page.locator('#usage-total')).toBeVisible();
  expect(await translateOf(page, 'openai', '#usage-by-provider *')).toEqual([false]);
  expect(await translateOf(page, 'openai', '#usage-provider option')).toEqual([false]);
  await goTo(page, 'view=events');
  await expect(page.locator('#usage-events .usage-event')).toHaveCount(1);
  for (const text of ['openai', 'gpt-4o-mini', 'ai-nvim']) {
    expect(await translateOf(page, text, '#usage-events *'), text).toEqual([false]);
  }
});
