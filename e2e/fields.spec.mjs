import { expect, test } from './load-guard.mjs';
import { goTo, openOptions } from './places.mjs';
import { startServer } from '../tests/helpers/server.mjs';

// a text field is 1rem or more (a smaller one makes a phone's browser zoom in when it gets the focus), and a
// field for a model id or an area name is not spell-checked.
test.use({ locale: 'en-US' });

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

/** The fields on the page now, with what the two tests want to know. */
const fields = (page) => page.evaluate(() => {
  const root = parseFloat(getComputedStyle(document.documentElement).fontSize);
  return [...document.querySelectorAll('textarea, select, input:not([type=checkbox]):not([type=radio])')].map((el) => ({
    id: el.id || el.name, rem: parseFloat(getComputedStyle(el).fontSize) / root, spellcheck: el.spellcheck,
  }));
});

test('every field is at least 1rem, and those of ids and names are not spell-checked', async ({ page }) => {
  await page.goto(await server.dashboardUrl());
  const seen = [];
  await expect(page.locator('#ask-prompt')).toBeVisible();
  seen.push(...(await fields(page)));
  await openJob(page);
  seen.push(...(await fields(page)));
  await goTo(page, 'entry=new');
  await expect(page.locator('#s-form')).toBeVisible();
  seen.push(...(await fields(page)));
  await goTo(page, 'view=usage');
  await expect(page.locator('#usage-range')).toBeVisible();
  seen.push(...(await fields(page)));
  await openOptions(page, 'Models');
  await expect(page.locator('#rule-text')).toBeVisible();
  seen.push(...(await fields(page)));
  await openOptions(page, 'Jobs');
  await expect(page.locator('#private-areas')).toBeVisible();
  seen.push(...(await fields(page)));

  expect(seen.map((field) => field.id)).toEqual(expect.arrayContaining([
    'ask-prompt', 'ask-model', 'job-markdown', 'job-model', 's-model', 'minutes', 'usage-provider', 'usage-range', 'rule-text', 'private-areas',
  ]));
  for (const { id, rem } of seen) expect(rem, id).toBeGreaterThanOrEqual(1);
  const checked = (id) => seen.find((field) => field.id === id).spellcheck;
  for (const id of ['ask-model', 'job-model', 's-model', 'private-areas']) expect(checked(id), id).toBe(false);
  expect(checked('ask-prompt')).toBe(true); // prose stays checked
});
