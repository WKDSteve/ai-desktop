import { expect, test } from './load-guard.mjs';
import { status } from './places.mjs';
import { startServer } from '../tests/helpers/server.mjs';

// The dashboard files come with a validator: a second load asks the server and is answered with 304 (not a full 200), and
// the page still works from the copy.
test.use({ locale: 'en-US' });

let server;
test.beforeAll(async () => {
  server = await startServer();
});
test.afterAll(async () => {
  await server?.stop?.();
});

test('a reload revalidates the dashboard files (304) and the page still works', async ({ page }) => {
  const url = await server.dashboardUrl();
  await page.goto(url);
  await expect(status(page, 'connection')).toContainText('Connected');

  const answers = {};
  page.on('response', (res) => {
    const name = new URL(res.url()).pathname;
    if (['/app.js', '/style.css'].includes(name)) answers[name] = res.status();
  });
  await page.reload();
  await expect(status(page, 'connection')).toContainText('Connected');
  expect(answers).toEqual({ '/app.js': 304, '/style.css': 304 });
});
