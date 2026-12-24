// The program behind the browser sheets (TESTS/sheets, the apps of .testing.lua): the real ai-desktop binary as the API
// tests start it (helpers/server.mjs: a config folder of its own, no key, no Ollama), a model on 127.0.0.1 that speaks
// the OpenAI protocol, and one job. It prints the address of the dashboard with a ticket, the job chosen. The ticket
// works once, so a sheet has one size.
//
//   node tests/helpers/sheet-server.mjs <config folder> [running]
//
// Without `running` the job waits in the list (prefilled) and the model answers at once; with it the job runs and its
// model never ends its answer.
import { mkdirSync, writeFileSync } from "node:fs";
import http from "node:http";
import path from "node:path";

import { startServer } from "./server.mjs";

const [configDir, mode] = process.argv.slice(2);
if (!configDir || (mode !== undefined && mode !== "running")) {
  console.error("usage: node tests/helpers/sheet-server.mjs <config folder> [running]");
  process.exit(2);
}
const running = mode === "running";

const chunk = (content) => `data: ${JSON.stringify({ choices: [{ delta: { content } }] })}\n\n`;
const model = http.createServer((req, res) => {
  req.resume();
  req.on("end", () => {
    res.writeHead(200, { "Content-Type": "text/event-stream" });
    res.write(chunk("the answer"));
    if (!running) return res.end("data: [DONE]\n\n");
    const beat = setInterval(() => res.write(chunk(" .")), 500);
    res.on("close", () => clearInterval(beat));
  });
});
await new Promise((resolve) => model.listen(0, "127.0.0.1", resolve));

mkdirSync(configDir, { recursive: true });
writeFileSync(
  path.join(configDir, "config.json"),
  JSON.stringify({
    version: 1,
    settings: {},
    custom_models: [{ id: "demo", provider: "openai-compatible", base_url: `http://127.0.0.1:${model.address().port}/v1` }],
  }),
);

const server = await startServer({ configDir, env: { AI_DESKTOP_DEFAULT_MODEL: "demo", AI_DESKTOP_JOBS_MODEL: "demo" } });
const job = await server.post("/jobs", {
  source: "tasks-desktop",
  task_id: "demo/paint-the-shed",
  title: "Paint the shed",
  markdown: "Paint the shed.\n",
  vault: configDir,
  area: "demo",
  mode: running ? "run" : "prefill",
});
if (job.status !== 201) {
  console.error(`the job was refused: ${job.status} ${job.text}`);
  await server.stop();
  process.exit(1);
}
console.log(await server.dashboardUrl(`job=${job.json.job_id}`));

// testing.nvim closes the standard input at the end of the sheet.
process.stdin.resume();
process.stdin.on("end", async () => {
  await server.stop();
  process.exit(0);
});
