// Before/after screenshots of the four redesigned views (Hub, System, Job, Schedule), light and dark, desktop and a
// phone width, against the real server. Not a test: a helper for the design review.
//
//   SHOT_DASH=<dashboard dir> SHOT_OUT=<out dir> SHOT_LABEL=before|after \
//     node --test-reporter=spec e2e/shots.mjs     (run with plain node; it is an async IIFE)
//
// SHOT_DASH lets the same server serve the checked-in "after" build or an older "before" build. SHOT_LABEL only decides
// whether the per-section shots (which need the switcher) are taken.
import { mkdirSync, readFileSync } from 'node:fs';
import path from 'node:path';
import { chromium } from 'playwright-core';
import { startServer } from '../tests/helpers/server.mjs';

const OUT = process.env.SHOT_OUT || path.join(process.cwd(), 'shots');
const DASH = process.env.SHOT_DASH; // absolute dir; default = the checked-in dashboard
const LABEL = process.env.SHOT_LABEL || 'after';
mkdirSync(OUT, { recursive: true });

const WIDTHS = { desktop: 1280, phone: 360 };
const SCHEMES = ['light', 'dark'];

const TASK = {
  source: 'tasks-desktop',
  task_id: 'ai-desktop/auftrag-von-aussen',
  title: 'Einen Auftrag von aussen annehmen',
  markdown: '---\ntitle: Ein Auftrag\n---\n\n## Akzeptanz\n\n- [ ] eins\n- [ ] zwei\n',
  vault: 'E:/repos/tasks-vault',
  area: 'ai-desktop',
  mode: 'prefill',
};

const server = await startServer(DASH ? { env: { AI_DESKTOP_DASHBOARD_DIR: DASH } } : {});
const secret = readFileSync(path.join(server.configDir, 'control.secret'), 'utf8').trim();
const auth = { Authorization: `Bearer ${secret}` };

// --- seed the hub, a job and a scheduled entry so the views have something to show ---
await server.put('/hub', { enabled: true });
for (const [id, name, account] of [
  ['laptop-claude', 'Laptop', 'Konto A'],
  ['tower-gpt', 'Tower', 'Konto B'],
]) {
  await server.post('/hub/participants', { id, provider: id.includes('gpt') ? 'openai' : 'claude', name, account, private_ok: true }, auth);
}
await server.put('/hub/orchestrator', { participant: 'laptop-claude', if_term: 0 }, auth);
const job = (await server.post('/jobs', TASK, auth)).json;

const browser = await chromium.launch({ channel: 'chrome' });
const shot = async (page, file) => page.screenshot({ path: path.join(OUT, `${LABEL}-${file}.png`), fullPage: true });

// Make one scheduled entry through the UI, and keep its id for the shots.
let entryId = 'new';
{
  const page = await browser.newPage({ viewport: { width: 1280, height: 900 } });
  await page.goto(await server.dashboardUrl('entry=new'));
  const main = page.locator('main');
  await main.locator('input[name="name"]').fill('Morgenüberblick');
  await main.locator('textarea[name="prompt"]').fill('Was ist offen?');
  await main.getByRole('button', { name: /^(Save|Speichern)$/ }).click();
  await page.waitForFunction(() => /entry=/.test(location.hash) && !/entry=new/.test(location.hash), null, { timeout: 5000 }).catch(() => {});
  const m = new URL(page.url()).hash.match(/entry=([^&]+)/);
  if (m) entryId = decodeURIComponent(m[1]);
  await page.close();
}

const views = [
  { view: 'hub', hash: 'view=hub', heading: /Hub/, sections: ['Teilnehmer', 'Participants', 'Rolle', 'Role'] },
  { view: 'system', hash: 'view=system', heading: /System/, sections: ['Maschinen', 'Machines'] },
  { view: 'job', hash: `job=${job.job_id}`, heading: /./, sections: ['Ergebnis', 'Result'] },
  { view: 'entry', hash: `entry=${entryId}`, heading: /./, sections: ['Läufe', 'Runs'] },
];

for (const scheme of SCHEMES) {
  for (const [name, width] of Object.entries(WIDTHS)) {
    const context = await browser.newContext({
      viewport: { width, height: width < 768 ? 800 : 900 },
      colorScheme: scheme,
      reducedMotion: 'reduce',
      locale: 'de-DE',
    });
    const page = await context.newPage();
    for (const v of views) {
      await page.goto(await server.dashboardUrl(v.hash));
      await page.getByRole('heading', { level: 1 }).first().waitFor({ timeout: 5000 }).catch(() => {});
      await page.waitForTimeout(300);
      await shot(page, `${v.view}-${scheme}-${name}`);
      // After only: the switcher exists, so also show a second section.
      if (LABEL === 'after') {
        for (const label of v.sections) {
          const tab = page.getByRole('tab', { name: label, exact: true });
          if (await tab.count()) {
            await tab.first().click();
            await page.waitForTimeout(200);
            await shot(page, `${v.view}-alt-${scheme}-${name}`);
            break;
          }
        }
      }
    }
    await context.close();
  }
}

await browser.close();
await server.stop();
console.log(`shots written to ${OUT} (label ${LABEL})`);
