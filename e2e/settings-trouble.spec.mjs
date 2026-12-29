import { expect, test } from './load-guard.mjs';
import { mkdirSync, mkdtempSync, rmdirSync, rmSync, writeFileSync } from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { openOptions, status, violations } from './places.mjs';
import { startServer } from '../tests/helpers/server.mjs';

// The notice of the dashboard while the settings in force are not the person's (docs/JOBS.md, "When the settings are
// lost"), against the real binary: it says what happened and what to do, and goes when the settings are saved.
test.use({ locale: 'en-US' });

let server;
let configDir;
const file = () => path.join(configDir, 'config.json');

test.beforeEach(() => {
  configDir = mkdtempSync(path.join(os.tmpdir(), 'ai-desktop-notice-'));
});
test.afterEach(async () => {
  await server?.stop?.();
  rmSync(configDir, { recursive: true, force: true });
});

const notice = (page) => page.locator('#settings-notice');
const save = (page) => page.getByRole('button', { name: 'Save job settings' });

async function accessible(page) {
  for (const colorScheme of ['light', 'dark']) {
    await page.emulateMedia({ colorScheme, reducedMotion: 'reduce' });
    await page.waitForTimeout(400); // the buttons fade to the new scheme (.btn transition)
    expect(await violations(page)).toEqual([]);
  }
}

test('a new installation shows no notice', async ({ page }) => {
  server = await startServer({ configDir });
  await page.goto(await server.dashboardUrl());
  await expect(status(page, 'connection')).toContainText('Connected');
  await openOptions(page, 'Jobs');
  await expect(page.locator('#jobs-enabled')).toBeEnabled();
  await expect(notice(page)).toBeHidden();
});

test('after a reset it names the backup, and saving ends it, also without private areas', async ({ page }) => {
  writeFileSync(file(), '{ broken');
  server = await startServer({ configDir });
  await page.goto(await server.dashboardUrl());
  await expect(notice(page)).toContainText(/config\.json\.corrupt-\d+/);
  await expect(notice(page)).toContainText(/own models again, then your private areas/);
  await page.getByRole('button', { name: 'Enter the private areas' }).click();
  await expect(page.locator('#private-areas')).toBeVisible();
  await accessible(page);
  await save(page).click();
  await expect(notice(page)).toBeHidden();
  await page.reload();
  await expect(status(page, 'connection')).toContainText('Connected');
  await openOptions(page, 'Jobs');
  await expect(page.locator('#jobs-enabled')).toBeEnabled();
  await expect(notice(page)).toBeHidden();
});

test('unreadable settings are said so, and nothing can be saved over them', async ({ page }) => {
  mkdirSync(file());
  server = await startServer({ configDir });
  await page.goto(await server.dashboardUrl());
  await expect(notice(page)).toContainText('config.json cannot be read');
  await expect(save(page)).toBeHidden();
  await openOptions(page, 'Jobs');
  await expect(page.locator('#private-areas')).toBeDisabled();
  await expect(page.locator('#jobs-enabled')).toBeDisabled();
  await accessible(page);
  rmdirSync(file());
  writeFileSync(file(), '{"version":1,"settings":{"private_areas":"demo"}}');
  await page.reload();
  await openOptions(page, 'Jobs');
  await expect(page.locator('#private-areas')).toHaveValue('demo');
  await expect(notice(page)).toBeHidden();
});
