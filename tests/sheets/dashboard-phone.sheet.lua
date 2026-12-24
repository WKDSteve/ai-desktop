-- The dashboard on the screen of a phone (Chromium with `touch = true`), against the real server:
--   testing sheets step dashboard-phone --headed
-- Measured: fields of 16 px and more (iOS Safari zooms into a smaller one), targets of 24 px and more (WCAG 2.5.8),
-- nothing wider than the screen. The same: e2e/touch.spec.mjs, e2e/overflow.spec.mjs. The zoom, the thumb and the
-- keyboard of a real phone stay by hand; the server listens on 127.0.0.1 only, so a phone needs a tunnel.

local SHOWN = "(el) => el.getClientRects().length > 0"
local FIELDS = "[...document.querySelectorAll('textarea, select, input:not([type=checkbox]):not([type=radio]):not([type=hidden])')].filter("
  .. SHOWN
  .. ")"
local SMALL = "[...document.querySelectorAll('button, summary, select, textarea, input:not([type=checkbox]):not([type=radio]):not([type=hidden])')].filter("
  .. SHOWN
  .. ").filter((el) => { const r = el.getBoundingClientRect(); return Math.min(r.width, r.height) < 24; }).length"

return {
  id = "ai-desktop.dashboard-phone",
  title = "Dashboard on a phone: no zoom into a field, targets of 24 px, the error at the field",
  task = "ai-desktop/abnahme-dashboard-auf-dem-handy-kein-zoom-ziele-und-fehler-am-feld",
  engine = "browser",
  app = "dashboard",
  touch = true,
  sizes = { { cols = 390, rows = 844 } },
  steps = {
    { open = "${link}" },
    {
      wait = "!document.querySelector('#job-detail').hidden && document.querySelector('#sse-status').textContent === 'Connected'",
      timeout = 15000,
    },
    { expect = "matchMedia('(pointer: coarse)').matches", note = "a touch screen" },
    { expect = "!document.querySelector('#job-settings').open" },
    { tap = "#job-settings summary", note = "a tap opens the settings of the jobs" },
    { wait = "document.querySelector('#job-settings').open" },
    { measure = FIELDS .. ".length", name = "fields shown", unit = "fields", min = 5 },
    {
      measure = "Math.min(..." .. FIELDS .. ".map((el) => parseFloat(getComputedStyle(el).fontSize)))",
      name = "smallest font of a field",
      unit = "px",
      min = 16,
    },
    { measure = SMALL, name = "targets under 24 px", unit = "targets", max = 0 },
    {
      measure = "document.documentElement.scrollWidth - document.documentElement.clientWidth",
      name = "wider than the screen by",
      unit = "px",
      max = 0,
    },
    { tap = "#ask-send", note = "send with nothing in the field" },
    { wait = { text = "Please enter a prompt." } },
    { expect = "document.activeElement.id === 'ask-prompt'", note = "the field has the focus" },
  },
  manual = {
    "iPhone (Safari) and Android (Chrome): a tap into prompt, model and the list of areas does not zoom the page",
    "On the phone the thumb hits the x of the provider choice and the line Job settings",
    "On the phone an empty prompt and Send: the keyboard stays open",
  },
}
