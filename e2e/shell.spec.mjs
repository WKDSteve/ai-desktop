import { checkFrame } from 'appkit-ui/shell-check';
import { expect, test } from './load-guard.mjs';
import { goTo, row, rows, sideways, status, violations } from './places.mjs';
import { startServer } from '../tests/helpers/server.mjs';

// The frame of the dashboard (ui/src/App.svelte, appkit-ui `shell`): the rail, the one list of the work, the tabs, the
// facts on the right. The kit tests its parts; here is what the dashboard puts into them.
test.use({ locale: 'en-US' });

let server;
test.beforeAll(async () => {
  server = await startServer({ env: { AI_DESKTOP_JOBS_PER_MINUTE: '1000', AI_DESKTOP_PRIVATE_AREAS: 'secret' } });
});
test.afterAll(async () => {
  await server?.stop?.();
});

async function send(over = {}) {
  const res = await server.post('/jobs', {
    source: 'tasks-desktop', task_id: 'demo/one', title: 'The first job', markdown: 'text\n', area: 'demo',
    vault: 'E:/repos/tasks-vault', mode: 'prefill', ...over,
  });
  expect(res.status, res.text).toBe(201);
  return res.json.job_id;
}
const tab = (page, name) => page.getByRole('tab', { name, exact: true });
// The tabs of the frame, not a view's own section switcher (Sections.svelte), which is also a tablist.
const frameTabs = (page) => page.locator('[data-surface="tabs"]').getByRole('tab');

for (const colorScheme of ['light', 'dark']) {
  for (const width of [1280, 900, 390]) {
    test(`every view keeps the marks of a frame and has no axe violation, ${width} px, ${colorScheme}`, async ({ page }) => {
      await page.emulateMedia({ colorScheme, reducedMotion: 'reduce' });
      await page.setViewportSize({ width, height: 800 });
      const id = await send();
      await page.goto(await server.dashboardUrl());
      await expect(status(page, 'connection')).toContainText('Connected');
      for (const place of ['view=ask', `job=${id}`, 'entry=new', 'view=usage', 'view=events', 'view=system']) {
        await goTo(page, place);
        await page.waitForTimeout(150);
        expect(await page.evaluate(checkFrame), place).toEqual([]);
        expect(await violations(page), place).toEqual([]);
        expect((await sideways(page)).extra, place).toBeLessThanOrEqual(0);
      }
    });
  }
}

test('the list sorts the work by what it needs, and a row opens it', async ({ page }) => {
  const id = await send({ title: 'Waits for me' });
  await page.goto(await server.dashboardUrl());
  await expect(page.locator('ul[data-list="needs"]').locator(`[data-id="${id}"]`)).toContainText('Waits for me');
  await expect(row(page, id)).not.toHaveAttribute('aria-current', 'true');
  await row(page, id).click();
  await expect(page.locator('#job-markdown')).toHaveValue('text\n');
  await expect(row(page, id)).toHaveAttribute('aria-current', 'true');
  expect(new URL(page.url()).hash).toBe(`#job=${id}`);
  await page.goBack();
  await expect(page.locator('#ask-prompt')).toBeVisible();
  await page.goForward();
  await expect(page.locator('#job-markdown')).toBeVisible();
});

test('what is open takes one tab, and a pinned one stays over a reload', async ({ page }) => {
  const [one, two] = [await send({ title: 'Pinned job' }), await send({ title: 'Passing job' })];
  await page.goto(await server.dashboardUrl(`job=${one}`));
  await expect(frameTabs(page)).toHaveText([/New question/, /Pinned job/]);
  await page.locator('[data-surface="tabs"]').getByRole('button', { name: /Pinned job/ }).first().click();
  await row(page, two).click();
  await expect(frameTabs(page)).toHaveCount(3);
  await expect(tab(page, 'Passing job')).toHaveAttribute('aria-selected', 'true');
  await page.reload();
  await expect(page.getByRole('tab', { name: /Pinned job/ })).toBeVisible();
  await page.getByRole('tab', { name: /Pinned job/ }).click();
  await expect(page.getByRole('heading', { level: 1 })).toHaveText('Pinned job');
  // the passing tab is gone with what stood in it
  await expect(frameTabs(page)).toHaveCount(2);
});

test('a pinned job that is gone says so, and its tab can be closed', async ({ page }) => {
  const id = await send({ title: 'Soon gone' });
  await page.goto(await server.dashboardUrl(`job=${id}`));
  await page.locator('[data-surface="tabs"]').getByRole('button', { name: /Soon gone/ }).first().click();
  expect((await server.del(`/jobs/${id}`)).status).toBeLessThan(300);
  await page.reload();
  await expect(page.locator('main')).toContainText('no longer there');
  await expect(page.locator('#job-markdown')).toHaveCount(0);
  await page.locator('main').getByRole('button').first().click();
  await expect(page.locator('#ask-prompt')).toBeVisible();
  await expect(frameTabs(page)).toHaveCount(1);
});

test('a job that is put away closes its own tab, not what was opened meanwhile', async ({ page }) => {
  const [slow, other] = [await send({ title: 'Put away' }), await send({ title: 'Opened meanwhile' })];
  await page.goto(await server.dashboardUrl(`job=${slow}`));
  await page.locator('[data-surface="tabs"]').getByRole('button', { name: /Put away/ }).first().click();
  let letGo;
  const held = new Promise((resolve) => { letGo = resolve; });
  await page.route(`**/jobs/${slow}`, async (route) => {
    if (route.request().method() === 'DELETE') await held;
    await route.continue();
  });
  await page.locator('#job-dismiss').click();
  await row(page, other).click();
  await expect(tab(page, 'Opened meanwhile')).toHaveAttribute('aria-selected', 'true');
  letGo();
  await expect(row(page, slow)).toHaveCount(0);
  await expect(frameTabs(page)).toHaveText([/New question/, /Opened meanwhile/]);
  await expect(tab(page, 'Opened meanwhile')).toHaveAttribute('aria-selected', 'true');
});

test('the title of a private job never reaches the storage of the browser', async ({ page }) => {
  const id = await send({ title: 'Customer Foo', area: 'secret' });
  await page.goto(await server.dashboardUrl(`job=${id}`));
  await expect(tab(page, 'Customer Foo')).toBeVisible();
  await page.locator('[data-surface="tabs"]').getByRole('button').last().click();
  await expect(page.getByRole('tab', { name: /Private job/ })).toBeVisible();
  const stored = await page.evaluate(() => JSON.stringify(Object.entries(localStorage)));
  expect(stored).toContain(id);
  expect(stored).not.toContain('Foo');
});

test('a job that comes in is shown at once, but never over a text somebody writes', async ({ page }) => {
  await page.goto(await server.dashboardUrl());
  await expect(status(page, 'connection')).toContainText('Connected');
  const first = await send({ title: 'Shown at once' });
  await expect(row(page, first)).toHaveAttribute('aria-current', 'true');

  await page.getByRole('button', { name: '+ New question' }).click();
  await expect(page.locator('#ask-prompt')).toBeFocused();
  await page.keyboard.type('half a sen');
  const second = await send({ title: 'Has to wait' });
  await expect(row(page, second)).toBeVisible();
  await page.waitForTimeout(300);
  await expect(row(page, second)).not.toHaveAttribute('aria-current', 'true');
  await expect(page.getByRole('status').filter({ hasText: 'Has to wait' })).toHaveCount(1);
  await page.keyboard.type('tence');
  await expect(page.locator('#ask-prompt')).toHaveValue('half a sentence');
});

test('two open pages both show a job that comes in', async ({ page, context }) => {
  const other = await context.newPage();
  for (const one of [page, other]) {
    await one.goto(await server.dashboardUrl());
    await expect(status(one, 'connection')).toContainText('Connected');
  }
  for (const title of ['First for both', 'Second for both']) {
    const id = await send({ title });
    for (const one of [page, other]) await expect(row(one, id)).toContainText(title);
  }
});

test('a job that comes in before the page is connected is shown once it is', async ({ page }) => {
  let letGo;
  const held = new Promise((resolve) => { letGo = resolve; });
  await page.route('**/events', async (route) => {
    await held;
    await route.continue();
  });
  const before = await send({ title: 'There already' });
  await page.goto(await server.dashboardUrl());
  await expect(row(page, before)).toBeVisible();
  const id = await send({ title: 'In between' });
  await page.waitForTimeout(300);
  await expect(row(page, id)).toHaveCount(0);
  letGo();
  await expect(row(page, id)).toHaveAttribute('aria-current', 'true');
});

test('what was typed into a job is there again after another view', async ({ page }) => {
  const id = await send();
  await page.goto(await server.dashboardUrl(`job=${id}`));
  await page.locator('#job-markdown').fill('changed');
  await goTo(page, 'view=usage');
  await expect(page.locator('#usage-by-provider')).toBeVisible();
  // the rail goes back to what was open
  await page.getByRole('navigation').getByRole('link', { name: 'Work' }).click();
  await expect(page.locator('#job-markdown')).toHaveValue('changed');
});

test('the side bars fold, and stay so over a reload', async ({ page }) => {
  const id = await send();
  await page.goto(await server.dashboardUrl(`job=${id}`));
  await expect(page.locator('#job-meta')).toBeVisible();
  await page.locator('[data-surface="aside"]').getByRole('button').last().click();
  await expect(page.locator('#job-meta')).toBeHidden();
  await page.reload();
  await expect(page.locator('#job-markdown')).toBeVisible();
  await expect(page.locator('#job-meta')).toBeHidden();
  await expect(rows(page, 'job').first()).toBeVisible();
});

for (const width of [900, 390]) {
  test(`a drawer closes for whatever is opened, ${width} px`, async ({ page }) => {
    await page.setViewportSize({ width, height: 800 });
    const id = await send({ title: 'Under the drawer' });
    await page.goto(await server.dashboardUrl());
    await expect(status(page, 'connection')).toContainText('Connected');
    const side = page.locator('[data-surface="side"]');
    const main = page.locator('main');
    const open = async () => {
      await page.locator('[data-shell-open="side"]').click();
      await expect(side).toBeVisible();
      await expect(main).toHaveAttribute('inert');
    };
    const isClosed = async () => {
      await expect(side).toBeHidden();
      await expect(main).not.toHaveAttribute('inert');
    };

    await open();
    await row(page, id).click();
    await isClosed();
    await expect(page.locator('#job-markdown')).toBeVisible();
    // the row of what is open already
    await open();
    await row(page, id).click();
    await isClosed();

    await open();
    await page.goBack();
    await isClosed();
    await expect(page.locator('#ask-prompt')).toBeVisible();

    // the header stays usable beside a drawer, and the question is open already
    await open();
    await page.getByRole('button', { name: '+ New question' }).click();
    await isClosed();
    await expect(page.locator('#ask-prompt')).toBeFocused();

    await page.locator('#ask-prompt').blur();
    await open();
    const next = await send({ title: 'Came in' });
    await isClosed();
    await expect(page.getByRole('heading', { level: 1 })).toHaveText('Came in');
    expect(new URL(page.url()).hash).toBe(`#job=${next}`);
  });
}

test('the whole way by keyboard: from the tabs into the job, and the options back out with Escape', async ({ page }) => {
  const id = await send({ title: 'By keyboard' });
  await page.goto(await server.dashboardUrl());
  await row(page, id).focus();
  await page.keyboard.press('Enter');
  await expect(tab(page, 'By keyboard')).toHaveAttribute('aria-selected', 'true');
  await tab(page, 'By keyboard').focus();
  await page.keyboard.press('ArrowLeft');
  await expect(tab(page, 'New question')).toBeFocused();
  const options = page.getByRole('button', { name: 'Options', exact: true });
  await options.focus();
  await page.keyboard.press('Enter');
  await expect(page.getByRole('dialog', { name: 'Options' })).toBeVisible();
  await page.keyboard.press('Escape');
  await expect(page.getByRole('dialog', { name: 'Options' })).toBeHidden();
  await expect(options).toBeFocused();
});
