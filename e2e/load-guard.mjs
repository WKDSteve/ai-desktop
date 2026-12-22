// The `test` of the browser tests: a page is only tested whole. When the runner runs out of socket buffers
// (`net::ERR_NO_BUFFER_SPACE`, seen 2026-10-31 and 2026-11-07) a page can lose its stylesheet and still run: axe passes
// on a page nobody sees, and a finger's drag ends at once. `loadWhole` loads such a page again; `guardPages` fails a test
// whose page lost a file anywhere else.
//
// One copy per app, no shared package (Stefan, 2026-11-07). A change here reaches the others by hand; the copies:
//   tasks-desktop  ui/e2e/fixtures.ts (the original, with the vault and the retry of a test), ui/e2e-web/
//   hub-desktop    ui/e2e/load-guard.ts, ui/e2e-web/load-guard.ts
//   testing-desktop ui/e2e/load-guard.ts, ui/e2e-web/load-guard.ts
//   rules-desktop  ui/e2e/load-guard.ts
//   ai-desktop     e2e/load-guard.mjs
// Tests of this file: load-guard.spec.mjs next to it.

import { test as base } from '@playwright/test';

/**
 * A request the machine could not make, whatever the page asked: Windows was out of socket buffers or of free ports
 * (`ERR_ADDRESS_IN_USE`, seen in tasks-desktop on 2026-11-13 and 2026-12-22), or the network interfaces of the machine
 * changed (Chrome then drops every connection, those to 127.0.0.1 too). Only what a runner
 * reported is here; a request the policy blocks or a missing file is a finding of the page and must stay one.
 */
export const MACHINE_FAULTS = ['net::ERR_NO_BUFFER_SPACE', 'net::ERR_NETWORK_CHANGED', 'net::ERR_ADDRESS_IN_USE'];

/**
 * Whether a line of the console only reports such a fault. A test that takes every line for a finding must not count it:
 * the browser writes it for the load that `loadWhole` repeats, and a file that stays lost fails the test there anyway.
 */
export const isMachineFault = (line) => MACHINE_FAULTS.some((fault) => line.includes(fault));

/** How often a page is loaded before the machine is named as the reason the test cannot go on. */
const LOAD_ATTEMPTS = 3;
const LOAD_PAUSE_MS = 1_000;
/** The start of the error of a load the machine did not let `loadWhole` repair. */
export const LOAD_GAVE_UP = 'the machine lost a file of the page';

/** The pages in `loadWhole` right now: it deals with what they lose, `guardPages` with everything else. */
const loading = new WeakSet();

/** The file a failed request lost, if it is a file a page needs and one of `faults` was the reason. */
function lostFile(request, faults) {
  const text = request.failure()?.errorText;
  if (text === undefined || !faults.includes(text)) return null;
  return ['stylesheet', 'script'].includes(request.resourceType()) ? `${request.url()} (${text})` : null;
}

/**
 * Load a page and see that its stylesheets and scripts came. The page is loaded again if not, the warning says so in the
 * log, and if the machine does not recover the test fails for that reason and not for a later symptom.
 */
export async function loadWhole(page, load, faults = MACHINE_FAULTS) {
  const lost = [];
  const note = (request) => {
    const file = lostFile(request, faults);
    if (file !== null) lost.push(file);
  };
  // `load` may be the `page.goto` of `guardPages`, which comes here again: only the outermost call ends the load.
  const outermost = !loading.has(page);
  loading.add(page);
  page.on('requestfailed', note);
  try {
    let response = await load();
    for (let attempt = 1; lost.length > 0; attempt += 1) {
      if (attempt >= LOAD_ATTEMPTS) throw new Error(`${LOAD_GAVE_UP} ${attempt} times: ${lost.join(', ')}`);
      console.warn(`a page is loaded again, the machine lost: ${lost.join(', ')}`);
      lost.length = 0;
      await page.waitForTimeout(LOAD_PAUSE_MS);
      response = await page.reload();
    }
    return response;
  } finally {
    page.off('requestfailed', note);
    if (outermost) loading.delete(page);
  }
}

/**
 * Keep every page of a context whole, the first one and the tabs a test opens later. `page.goto` goes through `loadWhole`.
 * What a page loses anywhere else (a window a click opens, a part loaded later, `page.reload`) cannot be repeated from
 * here, since a test may be in the middle of something: the function this returns fails the test for that reason.
 */
export function guardPages(context, faults = MACHINE_FAULTS) {
  const unrepaired = [];
  context.on('page', (page) => {
    const goto = page.goto.bind(page);
    page.goto = (url, options) => loadWhole(page, () => goto(url, options), faults);
  });
  // Of the context and not of each page: a window's first files can fail before the context reports the window.
  context.on('requestfailed', (request) => {
    const file = lostFile(request, faults);
    if (file === null) return;
    if (request.serviceWorker() !== null || !loading.has(request.frame().page())) unrepaired.push(file);
  });
  return () => {
    if (unrepaired.length > 0)
      throw new Error(`the machine lost a file outside a load that could repeat it: ${unrepaired.join(', ')}`);
  };
}

export const test = base.extend({
  context: async ({ context }, use) => {
    const check = guardPages(context);
    await use(context);
    check();
  },
});

export { expect } from '@playwright/test';
