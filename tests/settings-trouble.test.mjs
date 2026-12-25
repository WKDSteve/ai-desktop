// What ai-desktop does while its settings are not the person's (docs/JOBS.md, "When the settings are lost"), against
// the real binary: config.json cannot be read, or it was not valid and was moved aside. Nothing private may leave the
// machine unasked, the reason reaches the client as a sentence, and the settings count again without a restart.
import assert from "node:assert/strict";
import http from "node:http";
import { mkdirSync, mkdtempSync, readdirSync, rmdirSync, rmSync, writeFileSync } from "node:fs";
import os from "node:os";
import path from "node:path";
import { afterEach, beforeEach, describe, it } from "node:test";

import { startServer } from "./helpers/server.mjs";

const TASK = {
  source: "tasks-desktop",
  task_id: "demo/first-task",
  title: "First task",
  markdown: "---\ntitle: First task\n---\n",
  area: "demo",
  vault: "E:/repos/tasks-vault",
  mode: "prefill",
};
const CLOUD = "claude-haiku-4-5";
const RESET = /^the settings of ai-desktop were not valid and were reset[^\n]*only local models answer[^\n]*$/;
const UNREADABLE = /^ai-desktop cannot read its settings \(config\.json\)[^\n]*$/;

let configDir;
let server;
let ollama;
const file = () => path.join(configDir, "config.json");
const start = async () => {
  server = await startServer({ configDir, env: { AI_DESKTOP_JOBS_PER_MINUTE: "1000", AI_DESKTOP_OLLAMA_HOST: `http://127.0.0.1:${ollama.address().port}` } });
};
const state = async () => {
  const health = (await server.get("/health")).json.settings_state;
  assert.equal((await server.get("/settings")).json.trouble.state, health);
  return health;
};
const message = (res) => res.json?.error?.message ?? "";

beforeEach(async () => {
  // An Ollama that lists its models and answers nothing else.
  ollama = http.createServer((req, res) => {
    req.resume();
    res.statusCode = req.url === "/api/tags" ? 200 : 500;
    res.end(req.url === "/api/tags" ? JSON.stringify({ models: [{ name: "llama3:latest" }] }) : "{}");
  });
  await new Promise((resolve) => ollama.listen(0, "127.0.0.1", resolve));
  configDir = mkdtempSync(path.join(os.tmpdir(), "ai-desktop-trouble-"));
});
afterEach(async () => {
  await server?.stop();
  server = undefined;
  ollama.closeAllConnections();
  await new Promise((resolve) => ollama.close(resolve));
  rmSync(configDir, { recursive: true, force: true });
});

describe("the settings of the person are not in force", () => {
  it("a new installation is no such case", async () => {
    await start();
    assert.equal(await state(), "ok");
    const res = await server.post("/jobs", TASK);
    assert.equal(res.status, 201, res.text);
    assert.equal(res.json.private, false);
    // No key: the request was tried, not refused.
    assert.notEqual((await server.post("/ask", { prompt: "x", model: CLOUD })).status, 503);
  });

  it("config.json cannot be read: no job, only local models, and a sentence says why", async () => {
    mkdirSync(file()); // there, and not readable on any system
    await start();
    assert.equal(await state(), "unreadable");

    const job = await server.post("/jobs", TASK);
    assert.equal(job.status, 503);
    assert.match(message(job), UNREADABLE);
    assert.deepEqual((await server.get("/jobs")).json.jobs, []);

    for (const body of [{ model: CLOUD }, { model: "llama3", fallback: [CLOUD] }]) {
      const ask = await server.post("/ask", { prompt: "x", ...body });
      assert.equal(ask.status, 503);
      assert.match(message(ask), UNREADABLE);
      // The clients read the stream's data lines only (ai.nvim): the reason is one of them.
      const stream = await server.post("/ask/stream", { prompt: "x", ...body });
      const events = stream.text.split("\n").filter((line) => line.startsWith("data: "));
      assert.equal(events.length, 1, stream.text);
      assert.match(JSON.parse(events[0].slice(6)).error.message, UNREADABLE);
    }
    // A local model is asked (the stand-in answers no question).
    for (const body of [{}, { model: "llama3" }]) {
      const ask = await server.post("/ask", { prompt: "x", ...body });
      assert.equal(ask.status, 502);
      assert.match(message(ask), /^ollama: /);
    }
    const unknown = await server.post("/ask", { prompt: "x", model: "new" });
    assert.deepEqual([unknown.status, /; new is not known to stay on this machine/.test(message(unknown))], [503, true]);
    assert.equal((await server.put("/settings", { private_areas: "" })).status, 500);

    // Readable again, without a restart: judged by what the person had set.
    rmdirSync(file());
    writeFileSync(file(), JSON.stringify({ version: 1, settings: { private_areas: "demo" } }));
    assert.equal(await state(), "ok");
    const held = await server.post("/jobs", { ...TASK, mode: "run", model: CLOUD });
    assert.equal(held.json.status, "needs_confirmation", held.text);
    assert.equal((await server.post("/jobs", { ...TASK, area: "other" })).json.private, false);
  });

  it("config.json was not valid: every job is private, over a restart, until the settings are saved", async () => {
    writeFileSync(file(), '{"version":1,"settings":{"private_areas":"demo"');
    await start();
    const { trouble } = (await server.get("/settings")).json;
    assert.equal(trouble.state, "reset");
    assert.ok(readdirSync(configDir).includes(trouble.detail), trouble.detail);

    await server.put("/settings", { theme: "dark" });
    await server.stop();
    await start();
    assert.equal(await state(), "reset");

    const task = { ...TASK, area: "other", mode: "run", model: CLOUD };
    const held = (await server.post("/jobs", task)).json;
    assert.equal(held.status, "needs_confirmation");
    assert.equal(held.private, true);
    assert.match(held.note, /every job counts as private until they are saved again/);
    const again = await server.post(`/jobs/${held.job_id}/run`, { model: CLOUD });
    assert.equal(again.status, 409);

    // Saved: the waiting job is judged anew, by the settings of now.
    assert.equal((await server.put("/settings", { private_areas: "demo" })).json.trouble.state, "ok");
    assert.equal((await server.get(`/jobs/${held.job_id}`)).json.private, false);
    const waits = (await server.post("/jobs", { ...task, area: "demo" })).json;
    assert.equal(waits.status, "needs_confirmation");
    // No key is there, so the run ends at once; it went without a question.
    assert.equal((await server.post(`/jobs/${held.job_id}/run`, { model: CLOUD })).status, 200);
  });

  it("config.json was not valid: /ask goes to local models only, over a restart, until the settings are saved", async () => {
    // Its own model of that name was local; without the entry the name is Anthropic's.
    writeFileSync(file(), '{"version":1,"custom_models":[{"id":"claude-mine"');
    await start();
    await server.put("/settings", { theme: "dark" });
    await server.stop();
    await start();
    assert.equal(await state(), "reset");

    const away = [{ model: CLOUD }, { model: "claude-mine" }, { model: "claude-code" }, { fallback: ["llama3", CLOUD] }];
    for (const body of away) {
      const ask = await server.post("/ask", { prompt: "x", ...body });
      assert.equal(ask.status, 503, ask.text);
      assert.match(message(ask), RESET);
      const stream = await server.post("/ask/stream", { prompt: "x", ...body });
      const events = stream.text.split("\n").filter((line) => line.startsWith("data: "));
      assert.equal(events.length, 1, stream.text);
      assert.match(JSON.parse(events[0].slice(6)).error.message, RESET);
    }
    // A local model is asked (the stand-in answers no question).
    for (const body of [{}, { model: "llama3" }]) {
      const ask = await server.post("/ask", { prompt: "x", ...body });
      assert.equal(ask.status, 502, ask.text);
      assert.match(message(ask), /^ollama: /);
    }
    const unknown = await server.post("/ask", { prompt: "x", model: "new" });
    assert.deepEqual([unknown.status, /; new is not known to stay on this machine/.test(message(unknown))], [503, true]);

    // Saved, also without private areas: a cloud model is tried again (no key is there).
    assert.equal((await server.put("/settings", { confirm_reset: true })).json.trouble.state, "ok");
    const after = await server.post("/ask", { prompt: "x", model: CLOUD });
    assert.notEqual(after.status, 503);
    assert.doesNotMatch(message(after), RESET);
  });

  it("a job taken before its area became private is judged when it starts", async () => {
    await start();
    const { job_id: id, private: before } = (await server.post("/jobs", TASK)).json;
    assert.equal(before, false);
    await server.put("/settings", { private_areas: "demo" });
    assert.equal((await server.get("/jobs")).json.jobs[0].private, true);
    assert.equal((await server.post(`/jobs/${id}/run`, { model: CLOUD })).status, 409);
  });
});
