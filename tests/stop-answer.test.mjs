// Stop ends the connection to the model, not only what the dashboard shows: a model that nobody waits for any more must
// not go on writing (and, in the cloud, billing). The stand-in of Ollama says when its caller hung up.
import assert from "node:assert/strict";
import http from "node:http";
import { afterEach, beforeEach, describe, it } from "node:test";

import { startServer } from "./helpers/server.mjs";
import { waitForJob } from "./helpers/wait-for-job.mjs";

const TASK = {
  source: "tasks-desktop",
  task_id: "demo/first-task",
  title: "First task",
  markdown: "---\ntitle: First task\n---\n",
  area: "demo",
  vault: "E:/repos/tasks-vault",
  mode: "run",
  model: "llama3.1:8b",
};
const line = (response) => `${JSON.stringify({ response, done: false })}\n`;

describe("a stopped answer", () => {
  let listener;
  let server;
  let asked; // one entry per request: { closed: Promise, ended }
  let mode; // "silent": the model thinks for ever; "talking": it writes for ever; "ok": it answers

  beforeEach(async () => {
    asked = [];
    mode = "ok";
    listener = http.createServer((req, res) => {
      req.resume();
      if (req.url !== "/api/generate") {
        res.end(JSON.stringify({ models: [{ name: "llama3.1:8b" }] }));
        return;
      }
      const entry = { ended: false, written: 0 };
      entry.closed = new Promise((resolve) => res.on("close", () => resolve((entry.ended = !res.writableFinished))));
      asked.push(entry);
      if (mode === "silent") return;
      if (mode === "ok") {
        res.end(`${line("fine")}${JSON.stringify({ response: "", done: true })}\n`);
        return;
      }
      const timer = setInterval(() => {
        entry.written += 1;
        res.write(line("word "));
      }, 20);
      res.on("close", () => clearInterval(timer));
    });
    await new Promise((resolve) => listener.listen(0, "127.0.0.1", resolve));
    server = await startServer({
      env: { AI_DESKTOP_OLLAMA_HOST: `http://127.0.0.1:${listener.address().port}`, AI_DESKTOP_JOBS_PER_MINUTE: "1000" },
    });
  });
  afterEach(async () => {
    await server?.stop();
    listener.closeAllConnections();
    await new Promise((resolve) => listener.close(resolve));
  });

  async function start() {
    const res = await server.post("/jobs", TASK);
    assert.equal(res.status, 201, res.text);
    assert.equal(res.json.status, "running", res.text);
    return res.json.job_id;
  }
  const read = (id) => async () => (await server.get(`/jobs/${id}`)).json;
  async function until(done, what) {
    for (const end = Date.now() + 20000; !(await done()); await new Promise((r) => setTimeout(r, 20))) {
      assert.ok(Date.now() < end, what);
    }
  }
  // Long before the read timeout of a local model (minutes): only a stop ends it that soon.
  const hungUp = (entry) =>
    Promise.race([entry.closed, new Promise((resolve) => setTimeout(() => resolve("still connected"), 15000))]);

  it("in the middle of the answer: the connection ends and nothing more is read", async () => {
    mode = "talking";
    const id = await start();
    await until(async () => (await read(id)()).output?.includes("word"), "the answer began");
    const cancelled = await server.post(`/jobs/${id}/cancel`, {});
    assert.equal(cancelled.status, 200, cancelled.text);
    assert.equal(await hungUp(asked[0]), true);
    const output = (await read(id)()).output;
    await new Promise((resolve) => setTimeout(resolve, 300));
    const after = await read(id)();
    assert.equal(after.status, "cancelled");
    assert.equal(after.output, output);
  });

  it("while the model still thinks: the connection ends at once", async () => {
    mode = "silent";
    const id = await start();
    await until(() => asked.length === 1, "the model was asked");
    assert.equal((await server.post(`/jobs/${id}/cancel`, {})).status, 200);
    assert.equal(await hungUp(asked[0]), true);
    assert.equal((await read(id)()).status, "cancelled");
  });

  it("a job put away while it runs hangs up as well", async () => {
    mode = "silent";
    const id = await start();
    await until(() => asked.length === 1, "the model was asked");
    assert.equal((await server.del(`/jobs/${id}`)).status, 204);
    assert.equal(await hungUp(asked[0]), true);
  });

  it("the usage log says cancelled, and the next job is answered over the same pool of connections", async () => {
    mode = "talking";
    const id = await start();
    await until(() => asked[0]?.written > 2, "the answer began");
    await server.post(`/jobs/${id}/cancel`, {});
    await hungUp(asked[0]);
    let events;
    await until(async () => (events = (await server.get("/usage")).json.events).length === 1, "the run was logged");
    assert.equal(events[0].ok, false);
    assert.equal(events[0].error_kind, "cancelled");

    mode = "ok";
    const next = await start();
    const job = await waitForJob(read(next), (j) => j.status !== "running");
    assert.equal(job.status, "done", JSON.stringify(job));
    assert.equal(job.output, "fine");
  });
});
