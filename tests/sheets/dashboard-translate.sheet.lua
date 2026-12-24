-- Only a person can start the page translation of a browser (testing.nvim, docs/SHEETS.md "ask"):
--   testing sheets step dashboard-translate
-- That the names, ids and paths carry translate="no" is measured in e2e/translate.spec.mjs.
return {
  id = "ai-desktop.dashboard-translate",
  title = "Dashboard: the page translation of the browser leaves names, model ids and paths alone",
  task = "ai-desktop/abnahme-runde-ai-desktop-in-der-echten-app-im-browser-und-an",
  engine = "manual",
  steps = {
    {
      ask = "Dashboard with a job, a usage event and a backend error, translated by the browser into a third language: do"
        .. " OpenAI, Anthropic, Gemini, the prefixes gpt- claude- gemini-, the task id, the area, the model id and the"
        .. " provider names stay as they are, while the words around them are translated?",
    },
    {
      ask = "Still translated: can a job be chosen and run, and do its line and the usage list keep updating? Note the"
        .. " browser and its version.",
    },
  },
}
