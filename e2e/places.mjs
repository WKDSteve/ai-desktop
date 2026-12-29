// Where the things of the dashboard are (ui/src/App.svelte): what the specs ask the page for, named once.

/** A field of the status bar: connection, backends, jobs, models, cost, help. */
export const status = (page, id) => page.locator(`[data-status="${id}"]`);

/** The line of a job, a scheduled run or a branch in the list of the work. */
export const row = (page, id) => page.locator(`ul.work a[data-id="${id}"]`);
export const rows = (page, kind) => page.locator(`ul.work a[data-kind="${kind}"]`);

/** A page of the options: Models, Jobs, Schedule (its name in the language of the page). */
export async function openOptions(page, name, { options = 'Options' } = {}) {
  await page.getByRole('navigation').getByRole('button', { name: options, exact: true }).click();
  const float = page.getByRole('dialog', { name: options, exact: true });
  await float.getByText(name, { exact: true }).first().click();
  return float;
}

/** Another place of the page that is open, by its address. */
export const goTo = (page, hash) => page.evaluate((next) => { location.hash = next; }, hash);

/** axe over the whole page (or `include`), one line per finding. */
export async function violations(page, include) {
  const { default: AxeBuilder } = await import('@axe-core/playwright');
  const axe = new AxeBuilder({ page }).withTags(['wcag2a', 'wcag2aa', 'wcag21a', 'wcag21aa', 'best-practice']);
  if (include) axe.include(include);
  return (await axe.analyze()).violations.map((v) => [v.id, v.nodes.map((n) => n.html)]);
}

/** What reaches past the right edge of the window, and whether the page scrolls sideways for it. */
export const sideways = (page) => page.evaluate(() => ({
  extra: document.documentElement.scrollWidth - window.innerWidth,
  // what a scroll region holds may be wider than it
  past: [...document.querySelectorAll('body *')]
    .filter((el) => el.getBoundingClientRect().right > window.innerWidth + 1 && !el.closest('.scroll, .kit-status-line, [role=tablist]'))
    .map((el) => el.tagName.toLowerCase() + (el.id ? '#' + el.id : '') + (el.className ? '.' + el.className : '')),
}));
