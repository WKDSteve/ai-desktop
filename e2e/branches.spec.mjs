import { expect, test } from './load-guard.mjs';
import { goTo, rows, violations } from './places.mjs';
import { startServer } from '../tests/helpers/server.mjs';

// A kept branch in the list of the work (GET /jobs/branches): what a branch says, how to take it over, and that discarding asks
// first. The routes themselves are tested in tests/agent-worktree.test.mjs.
test.use({ locale: 'en-US', timezoneId: 'UTC' });

let server;
test.beforeAll(async () => {
  server = await startServer();
});
test.afterAll(async () => {
  await server?.stop?.();
});

const branch = (n, unpushed) => ({
  repo: 'E:/repos/demo app', name: 'demo app', branch: `ai-desktop/job-0123456789abcdef-${n}`, tip: String(n).repeat(40),
  when: '2026-12-24T06:05:00Z', subject: `<b>work ${n}</b>`, unpushed,
});

// The server of the page: a list, and the discards it was asked for.
async function open(page, branches) {
  const asked = [];
  await page.route(/\/jobs\/branches$/, (route) => route.fulfill({ json: { branches, problems: [] } }));
  await page.route(/\/jobs\/branches\/discard$/, (route) => {
    const body = route.request().postDataJSON();
    asked.push(body);
    branches.splice(branches.findIndex((b) => b.branch === body.branch), 1);
    return route.fulfill({ status: 204 });
  });
  await page.goto(await server.dashboardUrl());
  return asked;
}

test('a branch says what it holds and how to take it over; discarding asks first', async ({ page }) => {
  const asked = await open(page, [branch(1, 2), branch(2, 0)]);
  const kept = rows(page, 'branch');
  await expect(kept).toHaveCount(2);
  await expect(kept.first()).toContainText('<b>work 1</b>');
  await expect(kept.first()).toContainText('demo app');
  await expect(kept.first()).toContainText('2 commit(s) on no remote');
  await expect(kept.nth(1)).toContainText('on a remote by now');
  await kept.first().click();
  await expect(page.getByRole('heading', { level: 1 })).toHaveText('<b>work 1</b>');
  await expect(page.locator('#branch-meta')).toContainText('ai-desktop/job-0123456789abcdef-1');
  await expect(page.getByRole('region', { name: 'How to take it over' }).locator('code')).toHaveText([
    'git -C "E:/repos/demo app" push origin ai-desktop/job-0123456789abcdef-1:main',
    'git -C "E:/repos/demo app" cherry-pick origin/main..ai-desktop/job-0123456789abcdef-1',
  ]);

  const discard = page.locator('#branch-discard');
  const dialog = page.getByRole('dialog', { name: 'Discard the branch?' });
  await discard.click();
  await expect(dialog).toContainText('with 2 commit(s) that are nowhere else');
  await expect(dialog.getByRole('button', { name: 'Keep' })).toBeFocused();
  await page.keyboard.press('Enter');
  await expect(dialog).toBeHidden();
  await discard.click();
  await page.keyboard.press('Escape');
  await expect(dialog).toBeHidden();
  expect(asked).toEqual([]);

  await discard.click();
  await dialog.getByRole('button', { name: 'Discard' }).click();
  await expect(kept).toHaveCount(1);
  await expect(page.locator('#branches-status')).toHaveText('ai-desktop/job-0123456789abcdef-1 is deleted.');
  await expect(page.locator('#branches-status')).toBeFocused();
  expect(asked).toEqual([
    { repo: 'E:/repos/demo app', branch: 'ai-desktop/job-0123456789abcdef-1', tip: '1'.repeat(40) },
  ]);
});

test('Escape after a cancelled discard never repeats the earlier answer', async ({ page }) => {
  const asked = await open(page, [branch(1, 1), branch(2, 1)]);
  const discard = page.locator('#branch-discard');
  await rows(page, 'branch').first().click();
  await discard.click();
  await page.locator('#branch-dialog').getByRole('button', { name: 'Discard' }).click();
  await expect(rows(page, 'branch')).toHaveCount(1);
  await rows(page, 'branch').first().click();
  await discard.click();
  await page.keyboard.press('Escape');
  await expect(page.locator('#branch-dialog')).toBeHidden();
  await expect(rows(page, 'branch')).toHaveCount(1);
  expect(asked).toHaveLength(1);
});

test('without a kept branch the list has none, and the address of one says that it is gone', async ({ page }) => {
  await open(page, []);
  await expect(page.getByText('Nothing waits for you.')).toBeVisible();
  await expect(rows(page, 'branch')).toHaveCount(0);
  await goTo(page, 'branch=' + encodeURIComponent('E:/repos/demo app ai-desktop/job-0-1'));
  await expect(page.locator('main')).toContainText('no longer there');
});

for (const colorScheme of ['light', 'dark']) {
  test(`a branch and its question have no axe violation, ${colorScheme}`, async ({ page }) => {
    await page.emulateMedia({ colorScheme, reducedMotion: 'reduce' });
    await page.setViewportSize({ width: 360, height: 800 });
    await open(page, [branch(1, 2), branch(2, 0)]);
    await goTo(page, 'branch=' + encodeURIComponent(`${branch(1, 2).repo} ${branch(1, 2).branch}`));
    await expect(page.locator('#branch-discard')).toBeVisible();
    expect(await violations(page)).toEqual([]);
    expect(await page.evaluate(() => document.documentElement.scrollWidth)).toBeLessThanOrEqual(360);
    await page.locator('#branch-discard').click();
    expect(await violations(page)).toEqual([]);
  });
}
