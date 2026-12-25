// The routes of the scheduled runs (docs/SCHEDULE.md) against the real server: off by default, changed only by a person
// at the dashboard, run at their time by the server itself, and stopped for real.
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import http from "node:http";
import path from "node:path";
import { afterEach, beforeEach, describe, it } from "node:test";

import { NO_AUTH, startServer } from "./helpers/server.mjs";

describe("scheduled runs", () => {
  let listener;
  let server;
  let session;
  let asked; // the bodies Ollama got
  let hungUp; // resolves when the caller of a silent answer goes away
  let mode;

  beforeEach(async () => {
    asked = [];
    mode = "ok";
    listener = http.createServer((req, res) => {
      const chunks = [];
      req.on("data", (c) => chunks.push(c));
      req.on("end", () => {
        if (req.url !== "/api/generate") return res.end(JSON.stringify({ models: [{ name: "llama3.1:8b" }] }));
        asked.push(JSON.parse(Buffer.concat(chunks).toString("utf8")));
        if (mode === "silent") {
          hungUp = new Promise((resolve) => res.on("close", () => resolve(true)));
          return undefined;
        }
        return res.end(
          JSON.stringify({ response: "<img src=x onerror=alert(1)> all quiet", done: true, prompt_eval_count: 12, eval_count: 3 }),
        );
      });
    });
    await new Promise((resolve) => listener.listen(0, "127.0.0.1", resolve));
    server = await startServer({ env: { AI_DESKTOP_OLLAMA_HOST: `http://127.0.0.1:${listener.address().port}` } });
    session = await server.session();
  });
  afterEach(async () => {
    await server?.stop();
    listener.closeAllConnections();
    await new Promise((resolve) => listener.close(resolve));
  });

  const ENTRY = { name: "Overview", prompt: "What is up?", model: "llama3.1:8b" };
  async function add(over = {}) {
    const res = await server.post("/schedule", { ...ENTRY, ...over }, session);
    assert.equal(res.status, 201, res.text);
    return res.json.id;
  }
  async function until(done, what, ms = 20000) {
    for (const end = Date.now() + ms; ; await new Promise((r) => setTimeout(r, 50))) {
      const value = await done();
      if (value) return value;
      assert.ok(Date.now() < end, what);
    }
  }
  const lastRun = async (id) => (await server.get(`/schedule/${id}`)).json.runs[0];

  it("is off in a new installation, the whole and a new entry", async () => {
    const empty = await server.get("/schedule");
    assert.deepEqual([empty.status, empty.json.enabled, empty.json.entries], [200, false, []]);
    const id = await add();
    const entry = (await server.get(`/schedule/${id}`)).json;
    assert.deepEqual([entry.enabled, entry.next, entry.local, entry.runs], [false, "", true, []]);
  });

  it("reading takes a proof, changing takes the dashboard's session: the control secret is not enough", async () => {
    const id = await add();
    assert.equal((await server.get("/schedule", NO_AUTH)).status, 401);
    assert.equal((await server.get("/schedule")).status, 200);
    for (const headers of [NO_AUTH, {}]) {
      for (const [method, pathname, body] of [
        ["put", "/schedule", { enabled: true }],
        ["post", "/schedule", ENTRY],
        ["put", `/schedule/${id}`, { enabled: true }],
        ["post", `/schedule/${id}/run`, {}],
        ["post", `/schedule/${id}/cancel`, {}],
      ]) {
        assert.equal((await server[method](pathname, body, headers)).status, 401, `${method} ${pathname}`);
      }
      assert.equal((await server.del(`/schedule/${id}`, headers)).status, 401);
    }
    const list = (await server.get("/schedule")).json;
    assert.deepEqual([list.enabled, list.entries.length, list.entries[0].enabled], [false, 1, false]);
    assert.equal(asked.length, 0);
  });

  it("the server runs a due entry by itself, once, and keeps the text of the answer off the disk", async () => {
    // Two minutes from now at most: the minute after the next look at the clock.
    const at = new Date(Date.now() + 75000);
    const hhmm = `${String(at.getHours()).padStart(2, "0")}:${String(at.getMinutes()).padStart(2, "0")}`;
    const id = await add({ at: hhmm, enabled: true });
    assert.equal((await server.put("/schedule", { enabled: true }, session)).status, 200);
    assert.ok((await server.get(`/schedule/${id}`)).json.next.endsWith(hhmm));
    const run = await until(async () => {
      const last = await lastRun(id);
      return last && last.state !== "running" && last;
    }, "the entry ran at its time", 150000);
    assert.deepEqual([run.state, run.trigger, run.usd, run.input_tokens, run.output_tokens], ["done", "time", 0, 12, 3]);
    assert.equal(run.text, "<img src=x onerror=alert(1)> all quiet");
    await new Promise((resolve) => setTimeout(resolve, 11000)); // one more look at the clock
    assert.equal(asked.length, 1);
    assert.equal(asked[0].prompt, "What is up?");
    assert.equal(asked[0].truncate, false);
    const config = readFileSync(path.join(server.configDir, "config.json"), "utf8");
    assert.ok(config.includes("last_slot"));
    assert.ok(!config.includes("all quiet"));
    const { events } = (await server.get("/usage")).json;
    assert.deepEqual([events.length, events[0].prompt_tokens, events[0].model], [1, 12, "llama3.1:8b"]);
  });

  it("stop hangs up on the model, also when the entry is put away", async () => {
    mode = "silent";
    const id = await add();
    for (const end of [() => server.post(`/schedule/${id}/cancel`, {}, session), () => server.del(`/schedule/${id}`, session)]) {
      const before = asked.length;
      assert.equal((await server.post(`/schedule/${id}/run`, {}, session)).status, 200);
      await until(() => asked.length > before, "the model was asked");
      assert.ok((await end()).status < 300);
      assert.equal(await Promise.race([hungUp, new Promise((r) => setTimeout(() => r(false), 15000))]), true);
      await until(async () => !(await server.get(`/schedule/${id}`)).json.running, "the run ended"); // until then: 409
    }
    assert.equal((await server.get(`/schedule/${id}`)).status, 404);
  });

  it("asks before a model that is not local, by name", async () => {
    const refused = await server.post("/schedule", { ...ENTRY, model: "gpt-4o", enabled: true }, session);
    assert.deepEqual([refused.status, refused.json.status, refused.json.model], [409, "needs_confirmation", "gpt-4o"]);
    const id = await add({ model: "gpt-4o" }); // kept, but off
    const run = await server.post(`/schedule/${id}/run`, {}, session);
    assert.deepEqual([run.status, run.json.status], [409, "needs_confirmation"]);
    assert.equal((await server.get(`/schedule/${id}`)).json.runs.length, 0);
    const tasks = await server.post("/schedule", { ...ENTRY, model: "gpt-4o", source: "open_tasks", confirm_cloud: true }, session);
    assert.equal(tasks.status, 400, tasks.text);
  });
});
