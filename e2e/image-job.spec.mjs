import AxeBuilder from '@axe-core/playwright';
import { expect, test } from './load-guard.mjs';
import { existsSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import http from 'node:http';
import os from 'node:os';
import path from 'node:path';
import { startServer } from '../tests/helpers/server.mjs';

// The picture of an image job in the dashboard (docs/JOBS.md, "Images"), against the real binary: shown as <img> while
// it waits, kept or thrown away only by a click, and the reason when there is none. A local OpenAI-compatible mock
// plays the model. The routes themselves are tested in tests/image-jobs.test.mjs.
test.use({ locale: 'en-US' });

const SVG =
  '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 256 256" width="256" height="256">' +
  '<circle cx="128" cy="128" r="120" fill="#c00"/><path d="M128 40 L150 110 L220 110 Z" fill="#fd0"/></svg>';
const PROMPT = 'a red star <b>on</b> a horse';

let server;
let mock;
let configDir;
let answer = SVG;

test.beforeAll(async () => {
  mock = http.createServer((req, res) => {
    req.resume();
    req.on('end', () => {
      res.writeHead(200, { 'Content-Type': 'text/event-stream' });
      res.write(`data: ${JSON.stringify({ choices: [{ delta: { content: answer } }] })}\n\n`);
      res.end('data: [DONE]\n\n');
    });
  });
  await new Promise((resolve) => mock.listen(0, '127.0.0.1', resolve));
  configDir = mkdtempSync(path.join(os.tmpdir(), 'ai-desktop-e2e-image-'));
  writeFileSync(
    path.join(configDir, 'config.json'),
    JSON.stringify({
      version: 1,
      settings: { default_model: 'mock-local' },
      custom_models: [
        { id: 'mock-local', provider: 'openai-compatible', base_url: `http://127.0.0.1:${mock.address().port}/v1` },
      ],
    }),
  );
  server = await startServer({ configDir, env: { AI_DESKTOP_JOBS_PER_MINUTE: '1000' } });
});
test.afterAll(async () => {
  await server?.stop?.();
  await new Promise((r) => mock?.close(r));
  rmSync(configDir, { recursive: true, force: true });
});

// An image job that ended with what the model answered.
const secret = () => ({ Authorization: `Bearer ${readFileSync(path.join(configDir, 'control.secret'), 'utf8').trim()}` });
async function draw(text = SVG) {
  answer = text;
  const res = await server.post('/jobs', {
    source: 'tasks-desktop', task_id: 'demo/badge', title: 'Badge: riding', markdown: PROMPT,
    vault: 'E:/repos/tasks-vault', area: 'demo', mode: 'run', kind: 'image',
  }, secret());
  expect(res.status, res.text).toBe(201);
  const read = async () => (await server.get(`/jobs/${res.json.job_id}`)).json;
  await expect.poll(async () => (await read()).status).toBe('done');
  return read();
}

const open = async (page, job) => {
  await page.goto(await server.dashboardUrl());
  await page.locator(`#jobs-list [data-job="${job.id}"]`).click();
};
const picture = (page) => page.getByRole('img', { name: PROMPT });
const status = (page) => page.locator('#job-image-status');

test('the picture is an <img> with its prompt as text; nothing is answered without a click', async ({ page }) => {
  const job = await draw();
  const answers = [];
  page.on('request', (r) => { if (/\/image\/(accept|reject)$/.test(r.url())) answers.push(r.url()); });
  await open(page, job);
  await expect(picture(page)).toBeVisible();
  expect(await picture(page).evaluate((img) => [img.src.slice(0, 5), img.naturalWidth])).toEqual(['blob:', 256]);
  await expect(page.locator('#job-image-ask b')).toHaveCount(0);
  await expect(page.locator('#job-image a')).toHaveCount(0);
  await expect(page.getByRole('button', { name: 'Save and accept' }))
    .toHaveAccessibleDescription(/The app that asked for it can no longer get it/);
  expect(answers).toEqual([]);
  expect(existsSync(job.image.file)).toBe(true);
});

test('the picture is saved, then accepted, and its state stands in its place', async ({ page }) => {
  const job = await draw();
  await open(page, job);
  const download = page.waitForEvent('download');
  await page.getByRole('button', { name: 'Save and accept' }).click();
  const file = await download;
  expect(file.suggestedFilename()).toBe(`image-${job.id}.svg`);
  expect(readFileSync(await file.path(), 'utf8')).toBe(SVG);
  await expect(status(page)).toHaveText('Picture accepted.');
  await expect(status(page)).toBeFocused();
  await expect(page.locator('#job-image-ask')).toBeHidden();
  expect(existsSync(job.image.file)).toBe(false);
});

test('rejecting saves nothing and shows the state in its place', async ({ page }) => {
  const job = await draw();
  let saved = 0;
  page.on('download', () => { saved += 1; });
  await open(page, job);
  await page.getByRole('button', { name: 'Reject' }).click();
  await expect(status(page)).toHaveText('Picture rejected.');
  await expect(page.locator('#job-image-ask')).toBeHidden();
  expect(saved).toBe(0);
  expect(existsSync(job.image.file)).toBe(false);
});

test('a picture the app accepted meanwhile is said to be answered, not an error', async ({ page }) => {
  const job = await draw();
  await page.route(/\/image\/accept$/, async (route) => {
    expect((await server.post(`/jobs/${job.id}/image/accept`, {}, secret())).status).toBe(200);
    await route.continue();
  });
  await open(page, job);
  await page.getByRole('button', { name: 'Save and accept' }).click();
  await expect(status(page)).toHaveText('Already answered elsewhere: Picture accepted.');
  await expect(page.locator('#job-image-ask')).toBeHidden();
});

test('when the answer does not arrive, the picture is saved already and can be answered again', async ({ page }) => {
  const job = await draw();
  await page.route(/\/image\/accept$/, (route) => route.abort());
  await open(page, job);
  const download = page.waitForEvent('download');
  await page.getByRole('button', { name: 'Save and accept' }).click();
  expect(readFileSync(await (await download).path(), 'utf8')).toBe(SVG);
  await expect(status(page)).toContainText('Error');
  await expect(page.getByRole('button', { name: 'Reject' })).toBeEnabled();
});

test('the address of the picture is let go when the job changes or is put away', async ({ page }) => {
  const [one, two] = [await draw(), await draw()];
  const gone = (src) => page.evaluate((url) => new Promise((resolve) => {
    const img = new Image();
    img.onload = () => resolve(false);
    img.onerror = () => resolve(true);
    img.src = url;
  }), src);
  await open(page, one);
  await expect(picture(page)).toBeVisible();
  const first = await picture(page).getAttribute('src');
  expect(await gone(first)).toBe(false);
  await page.locator(`#jobs-list [data-job="${two.id}"]`).click();
  await expect(picture(page)).toBeVisible();
  const second = await picture(page).getAttribute('src');
  expect(second).not.toBe(first);
  expect(await gone(first)).toBe(true);
  await page.getByRole('button', { name: 'Put away' }).click();
  await expect(page.locator('#job-detail')).toBeHidden();
  expect(await gone(second)).toBe(true);
});

test('while the next job is read, the picture of the one before is gone with its buttons', async ({ page }) => {
  const [one, two] = [await draw(), await draw()];
  let release;
  const held = new Promise((resolve) => { release = resolve; });
  await page.route(new RegExp(`/jobs/${two.id}$`), async (route) => {
    await held;
    await route.continue();
  });
  await open(page, one);
  await expect(picture(page)).toBeVisible();
  await page.locator(`#jobs-list [data-job="${two.id}"]`).click();
  await expect(page.locator('#jobs-list [aria-current]')).toHaveAttribute('data-job', two.id);
  expect(await page.locator('#job-image').isVisible()).toBe(false);
  release();
  await expect(picture(page)).toBeVisible();
});

// The server keeps no such SVG (tests/image-jobs.test.mjs); this is the second line, should one ever come through.
test('an SVG with a script, onload and outside references runs nothing and loads nothing', async ({ page }) => {
  const asked = [];
  const outside = http.createServer((req, res) => { asked.push(req.url); res.end(); });
  await new Promise((resolve) => outside.listen(0, '127.0.0.1', resolve));
  try {
    const at = `http://127.0.0.1:${outside.address().port}`;
    const run = (how) => `new Image().src='${at}/${how}';document.title='${how}';parent.document.title='${how}'`;
    const evil = `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 256 256" width="256" height="256" onload="${run('onload')}">`
      + `<style>@import url(${at}/import);rect{fill:url(${at}/fill#a)}</style><script>${run('script')}</script>`
      + `<script href="${at}/src"/><image href="${at}/image" width="9" height="9"/><rect width="99" height="99"/></svg>`;
    const job = await draw();
    await page.route(new RegExp(`/jobs/${job.id}$`), async (route) => {
      const response = await route.fetch();
      const body = await response.json();
      body.image.bytes = Buffer.byteLength(evil);
      await route.fulfill({ response, json: body });
    });
    await page.route(/\/jobs\/[0-9a-f]+\/image$/, (route) => route.fulfill({ contentType: 'image/svg+xml', body: evil }));
    await page.goto(await server.dashboardUrl());
    const title = await page.title();
    await page.locator(`#jobs-list [data-job="${job.id}"]`).click();
    await expect(picture(page)).toBeVisible();
    expect(await picture(page).evaluate((img) => img.naturalWidth)).toBe(256);
    await page.waitForTimeout(500);
    expect(await page.title()).toBe(title);
    expect(asked).toEqual([]);
    // The listener does hear a request, so its silence says something.
    await fetch(`${at}/heard`);
    expect(asked).toEqual(['/heard']);
  } finally {
    outside.closeAllConnections();
    await new Promise((resolve) => outside.close(resolve));
  }
});

test('a job without a picture says why, and another job shows no picture of it', async ({ page }) => {
  const good = await draw();
  const bad = await draw('I cannot draw that.');
  expect(bad.image_error).toBeTruthy();
  await open(page, good);
  await expect(picture(page)).toBeVisible();
  await page.locator(`#jobs-list [data-job="${bad.id}"]`).click();
  await expect(status(page)).toHaveText(`No picture: ${bad.image_error}`);
  await expect(page.locator('#job-image-ask')).toBeHidden();
  expect(await page.locator('#job-image-view').getAttribute('src')).toBe(null);
});

for (const [what, reply] of [
  ['another format', { contentType: 'text/html', body: SVG }],
  ['another size', { contentType: 'image/svg+xml', body: SVG + ' ' }],
]) {
  test(`${what} than the job names is not shown`, async ({ page }) => {
    const job = await draw();
    await page.route(/\/jobs\/[0-9a-f]+\/image$/, (route) => route.fulfill(reply));
    await open(page, job);
    await expect(status(page)).toHaveText('Picture not readable: its format or size is not that of the job.');
    await expect(page.locator('#job-image-ask')).toBeHidden();
  });
}

for (const colorScheme of ['light', 'dark']) {
  test(`the picture and its error have no axe violation, ${colorScheme}`, async ({ page }) => {
    const good = await draw();
    const bad = await draw('I cannot draw that.');
    await page.emulateMedia({ colorScheme, reducedMotion: 'reduce' });
    await page.setViewportSize({ width: 360, height: 800 });
    const check = async () => (await new AxeBuilder({ page }).include('#jobs-card').analyze()).violations.map((v) => [v.id, v.nodes.map((n) => n.html)]);
    await open(page, good);
    await expect(picture(page)).toBeVisible();
    expect(await check()).toEqual([]);
    expect(await page.evaluate(() => document.documentElement.scrollWidth)).toBeLessThanOrEqual(360);
    if (process.env.SHOTS) await page.locator('#jobs-card').screenshot({ path: `${process.env.SHOTS}/image-${colorScheme}.png` });
    await page.locator(`#jobs-list [data-job="${bad.id}"]`).click();
    await expect(status(page)).toContainText('No picture: ');
    expect(await check()).toEqual([]);
  });
}
