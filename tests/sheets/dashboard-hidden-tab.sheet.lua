-- A tab nobody sees does not read a running job, against the real server with a job that keeps running (the app
-- `dashboard-running-job` of .testing.lua):
--   testing sheets step dashboard-hidden-tab --headed
-- Counted are the requests the browser itself lists for the job. The page is told that it is hidden, as in
-- e2e/visibility.spec.mjs, which also covers the reconnect of the event stream: a sheet cannot stop its server.

local SETUP = [[(() => {
  const id = location.hash.match(/job=([0-9a-f]+)/)[1];
  window.sheetReads = () => performance.getEntriesByType('resource').filter((e) => e.name.endsWith('/jobs/' + id)).length;
  window.sheetHide = (hidden) => {
    Object.defineProperty(document, 'hidden', { configurable: true, get: () => hidden });
    document.dispatchEvent(new Event('visibilitychange'));
    window.sheetAt = window.sheetReads();
    return true;
  };
  return true;
})()]]

return {
  id = "ai-desktop.dashboard-hidden-tab",
  title = "Dashboard: a hidden tab does not poll a running job and reads it at once when shown again",
  task = "ai-desktop/abnahme-runde-ai-desktop-in-der-echten-app-im-browser-und-an",
  engine = "browser",
  app = "dashboard-running-job",
  sizes = { { cols = 1280, rows = 900 } },
  steps = {
    { open = "${link}" },
    {
      wait = "document.querySelector('#job-output')?.textContent.includes('the answer')",
      timeout = 15000,
      note = "the running job shows its output",
    },
    { expect = SETUP },
    { expect = "(window.sheetAt = sheetReads(), true)" },
    { wait = "sheetReads() > sheetAt + 1", timeout = 10000, note = "a tab in front reads the job again and again" },
    { expect = "sheetHide(true)", note = "the tab is hidden" },
    {
      measure = "(async () => { const nap = (ms) => new Promise((r) => setTimeout(r, ms)); await nap(1500);"
        .. " const before = sheetReads(); await nap(3000); return sheetReads() - before; })()",
      name = "reads of the job while the tab is hidden",
      unit = "requests",
      max = 0,
      timeout = 10000,
    },
    { expect = "sheetHide(false)", note = "the tab is shown again" },
    { wait = "sheetReads() > sheetAt", timeout = 2000, note = "read at once" },
  },
  manual = {
    "Stop ai-desktop and start it again while the tab is in the background: no request until the tab is shown, then Connected",
    "A minimized window behaves like a tab in the background",
  },
}
