-- The texts a person has begun in the dashboard, against the real server (the app `dashboard` of .testing.lua):
--   testing sheets step dashboard-draft --headed
-- The prompt survives a reload and goes once its answer is in; an edited job text makes the browser ask before the page
-- goes; an empty prompt is named at its field. The same against stand-in answers: e2e/draft.spec.mjs,
-- e2e/form-errors.spec.mjs. The dialog of the browser itself is not shown to a script: the sheet reads that the page
-- asks for it.

local RELOAD = "(window.sheetBefore = true, setTimeout(() => location.reload(), 0), true)"
local RELOADED =
  "window.sheetBefore === undefined && document.querySelector('[data-status=\"connection\"]')?.textContent.includes('Connected')"
local ASKS = "!window.dispatchEvent(new Event('beforeunload', { cancelable: true }))"

return {
  id = "ai-desktop.dashboard-draft",
  title = "Dashboard: a prompt survives a reload, an edited job asks before it is lost, an empty prompt is named",
  task = "ai-desktop/abnahme-runde-ai-desktop-in-der-echten-app-im-browser-und-an",
  engine = "browser",
  app = "dashboard",
  sizes = { { cols = 1280, rows = 900 } },
  steps = {
    { open = "${link}", note = "the dashboard, logged in with the ticket of its address" },
    {
      wait = "document.querySelector('[data-status=\"connection\"]')?.textContent.includes('Connected')",
      timeout = 15000,
      note = "connected",
    },
    { expect = "!location.href.includes('ticket=')", note = "the ticket has left the address" },
    { click = "#new-question", note = "the job of the address is open: over to a question" },
    { wait = "!!document.querySelector('#ask-send')", timeout = 5000 },
    { click = "#ask-send", note = "send with nothing in the field" },
    {
      expect = "document.activeElement.id === 'ask-prompt' && document.querySelector('#ask-prompt').getAttribute('aria-invalid') === 'true'",
      note = "the field has the focus and is marked",
    },
    { wait = { text = "Please enter a prompt." }, note = "the message stands at the field" },
    { fill = "#ask-prompt", value = "draft: what is 6 times 7?" },
    { expect = RELOAD },
    { wait = RELOADED, timeout = 15000, note = "loaded again, still logged in" },
    {
      expect = "document.querySelector('#ask-prompt').value === 'draft: what is 6 times 7?'",
      note = "the prompt is still there",
    },
    { fill = "#ask-model", value = "demo", note = "the stand-in model" },
    { click = "#ask-send" },
    {
      wait = "document.querySelector('#ask-output')?.textContent === 'the answer'",
      timeout = 15000,
      note = "the model answered",
    },
    { wait = "document.querySelector('#ask-status').textContent === 'Done.'", timeout = 5000 },
    { expect = RELOAD },
    { wait = RELOADED, timeout = 15000 },
    {
      expect = "document.querySelector('#ask-prompt').value === ''",
      note = "after its answer the prompt is gone",
    },
    {
      click = "ul.work a[data-kind=job]",
      note = "the job in the list of the work",
    },
    {
      wait = "document.querySelector('#job-markdown')?.value === 'Paint the shed.\\n'",
      timeout = 5000,
    },
    { expect = "!(" .. ASKS .. ")", note = "an unchanged job text does not hold the page" },
    { fill = "#job-markdown", value = "Paint the shed red." },
    { expect = ASKS, note = "an edited one does" },
  },
  manual = {
    "With NVDA or VoiceOver: an empty prompt and Send reads out the message at the field",
    "An edited job text, then closing the tab: the browser shows its question",
  },
}
