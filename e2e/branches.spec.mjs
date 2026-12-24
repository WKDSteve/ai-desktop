import AxeBuilder from '@axe-core/playwright';
import { expect, test } from './load-guard.mjs';
import { startServer } from '../tests/helpers/server.mjs';

// The "Kept branches" tile (GET /jobs/branches): what a branch says, how to take it over, and that discarding asks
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
  const rows = page.locator('#branches-list li');
  await expect(rows).toHaveCount(2);
  await expect(rows.first()).toContainText('demo app · <b>work 1</b>');
  await expect(rows.first()).toContainText('2 commit(s) on no remote');
  await expect(rows.nth(1)).toContainText('on a remote by now');
  await rows.first().getByText('How to take it over').click();
  await expect(rows.first().locator('code')).toHaveText([
    'git -C "E:/repos/demo app" push origin ai-desktop/job-0123456789abcdef-1:main',
    'git -C "E:/repos/demo app" cherry-pick origin/main..ai-desktop/job-0123456789abcdef-1',
  ]);

  const discard = page.getByRole('button', { name: 'Discard ai-desktop/job-0123456789abcdef-1 in demo app' });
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
  await expect(rows).toHaveCount(1);
  await expect(page.locator('#branches-status')).toHaveText('ai-desktop/job-0123456789abcdef-1 is deleted.');
  await expect(page.locator('#branches-status')).toBeFocused();
  expect(asked).toEqual([
    { repo: 'E:/repos/demo app', branch: 'ai-desktop/job-0123456789abcdef-1', tip: '1'.repeat(40) },
  ]);
});

test('Escape after a cancelled discard never repeats the earlier answer', async ({ page }) => {
  const asked = await open(page, [branch(1, 1), branch(2, 1)]);
  const buttons = page.locator('#branches-list button');
  await buttons.first().click();
  await page.locator('#branch-dialog').getByRole('button', { name: 'Discard' }).click();
  await expect(buttons).toHaveCount(1);
  await buttons.first().click();
  await page.keyboard.press('Escape');
  await expect(page.locator('#branch-dialog')).toBeHidden();
  await expect(buttons).toHaveCount(1);
  expect(asked).toHaveLength(1);
});

test('without a kept branch there is no tile', async ({ page }) => {
  await open(page, []);
  await expect(page.locator('#backends-status')).not.toHaveText(/loading/i);
  await expect(page.locator('#branches-card')).toBeHidden();
});

for (const colorScheme of ['light', 'dark']) {
  test(`the tile and its question have no axe violation, ${colorScheme}`, async ({ page }) => {
    await page.emulateMedia({ colorScheme, reducedMotion: 'reduce' });
    await page.setViewportSize({ width: 360, height: 800 });
    await open(page, [branch(1, 2), branch(2, 0)]);
    await page.getByText('How to take it over').first().click();
    const check = async () => (await new AxeBuilder({ page }).analyze()).violations.map((v) => [v.id, v.nodes.map((n) => n.html)]);
    expect(await check()).toEqual([]);
    expect(await page.evaluate(() => document.documentElement.scrollWidth)).toBeLessThanOrEqual(360);
    await page.locator('#branches-list button').first().click();
    expect(await check()).toEqual([]);
  });
}
