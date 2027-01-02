import { expect, test } from './load-guard.mjs';
import { violations } from './places.mjs';
import { startServer } from '../tests/helpers/server.mjs';

// The section switcher (ui/src/lib/Sections.svelte): the big views show one section at a time. A tablist, the WAI-ARIA
// tabs pattern: one Tab stop, the arrow keys move the focus and the section follows it, and the selected section is
// never told by colour alone. Here on the Hub (three sections) and the System view (two).
test.use({ locale: 'en-US', timezoneId: 'UTC' });

let server;
test.beforeEach(async () => {
  server = await startServer();
});
test.afterEach(async () => {
  await server?.stop?.();
});

const tablist = (page, name) => page.getByRole('tablist', { name });
const tab = (page, name) => page.getByRole('tab', { name, exact: true });

async function openHub(page) {
  await page.goto(await server.dashboardUrl('view=hub'));
  await expect(page.getByRole('heading', { name: 'Hub', level: 1 })).toBeVisible();
  await expect(tablist(page, 'Sections of the hub')).toBeVisible();
}

test('the hub shows one section at a time, and the tabs say which', async ({ page }) => {
  await openHub(page);
  const settings = page.locator('#hub-panel-settings');
  const role = page.locator('#hub-panel-role');
  const participants = page.locator('#hub-panel-participants');

  // Settings first: its panel is shown, the other two are hidden, and exactly one tab is selected.
  await expect(settings).toBeVisible();
  await expect(role).toBeHidden();
  await expect(participants).toBeHidden();
  await expect(page.locator('#hub-enabled')).toBeVisible();
  await expect(tab(page, 'Settings')).toHaveAttribute('aria-selected', 'true');
  // Exactly one section selected (scoped to this tablist; the frame's TabStrip is another).
  await expect(tablist(page, 'Sections of the hub').getByRole('tab', { selected: true })).toHaveCount(1);

  // A click opens another, and only that one.
  await tab(page, 'Participants').click();
  await expect(participants).toBeVisible();
  await expect(settings).toBeHidden();
  await expect(role).toBeHidden();
  await expect(page.getByRole('form', { name: 'Add a participant' })).toBeVisible();
  await expect(tab(page, 'Participants')).toHaveAttribute('aria-selected', 'true');
});

test('the keyboard is one stop, and the section follows the focus', async ({ page }) => {
  await openHub(page);
  // One Tab stop: only the selected tab is in the tab order, the others are reached by the arrow keys.
  await expect(tab(page, 'Settings')).toHaveAttribute('tabindex', '0');
  await expect(tab(page, 'Role')).toHaveAttribute('tabindex', '-1');
  await expect(tab(page, 'Participants')).toHaveAttribute('tabindex', '-1');

  await tab(page, 'Settings').focus();
  await page.keyboard.press('ArrowRight');
  await expect(tab(page, 'Role')).toBeFocused();
  await expect(page.locator('#hub-panel-role')).toBeVisible(); // selection follows the focus
  await expect(page.locator('#hub-panel-settings')).toBeHidden();

  await page.keyboard.press('End');
  await expect(tab(page, 'Participants')).toBeFocused();
  await expect(page.locator('#hub-panel-participants')).toBeVisible();

  await page.keyboard.press('Home');
  await expect(tab(page, 'Settings')).toBeFocused();
  await expect(page.locator('#hub-panel-settings')).toBeVisible();

  // It wraps: Left from the first lands on the last.
  await page.keyboard.press('ArrowLeft');
  await expect(tab(page, 'Participants')).toBeFocused();
});

test('the system view splits into connection and machines', async ({ page }) => {
  await page.goto(await server.dashboardUrl('view=system'));
  await expect(page.getByRole('heading', { name: 'System', level: 1 })).toBeVisible();
  await expect(page.locator('#system-panel-connection')).toBeVisible();
  await expect(page.locator('#backends-list')).toBeVisible();
  await expect(page.locator('#system-panel-machines')).toBeHidden();

  await tab(page, 'Machines').click();
  await expect(page.locator('#system-panel-machines')).toBeVisible();
  await expect(page.locator('#system-panel-connection')).toBeHidden();
});

for (const scheme of ['light', 'dark']) {
  test(`the switcher is clean for axe, ${scheme}`, async ({ page }) => {
    await page.emulateMedia({ colorScheme: scheme, reducedMotion: 'reduce' });
    await openHub(page);
    expect(await violations(page)).toEqual([]);
    await tab(page, 'Role').click();
    expect(await violations(page)).toEqual([]);
  });
}
