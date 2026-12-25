// The general rule about AI models (docs/MODEL-RULE.md) against the real server: its routes, and that every start of a
// model heeds it. What the text means is held to the cases of lib.nvim in tests/unit/test_model_rule.cpp. Claude Code is
// a stand-in (fake_claude), the other models are listeners of this file; no test reaches a provider.
import assert from "node:assert/strict";
import { existsSync, mkdirSync, mkdtempSync, readFileSync, writeFileSync } from "node:fs";
import http from "node:http";
import os from "node:os";
import path from "node:path";
import { after, before, beforeEach, describe, it } from "node:test";

import { removeTree } from "./helpers/remove-tree.mjs";
import { binaryPath, startServer } from "./helpers/server.mjs";

const exe = process.platform === "win32" ? ".exe" : "";
const fakeClaude = path.join(path.dirname(binaryPath()), `fake_claude${exe}`);

const sse = (text) => [...text.matchAll(/^data: (\{.*)$/gm)].map((m) => JSON.parse(m[1]));

describe("the rule about models", { skip: !existsSync(fakeClaude) && "build the test doubles first" }, () => {
  let root;
  let server;
  let session;
  let backend;
  let asked; // how often the local stand-in was asked
  const claudeLog = () => path.join(root, "claude.log");
  const ruleFile = () => path.join(root, "rule", "model-rule.json");
  const runsOfClaude = () =>
    existsSync(claudeLog()) ? readFileSync(claudeLog(), "utf8").trim().split("\n").map((l) => JSON.parse(l)) : [];

  before(async () => {
    root = mkdtempSync(path.join(os.tmpdir(), "ai-desktop-rule-"));
    backend = http.createServer((req, res) => {
      const chunks = [];
      req.on("data", (c) => chunks.push(c));
      req.on("end", () => {
        if (req.method === "GET") return res.end('{"models":[{"name":"house"},{"name":"llama3.1:8b"},{"name":"mine","remote_host":"https://ollama.com:443"},{"name":"claude-opus-merge:7b"}]}');
        asked += 1;
        if (req.url === "/api/generate") {
          const text = JSON.stringify({ response: "here", done: true });
          return res.end(text + "\n");
        }
        if (JSON.parse(Buffer.concat(chunks).toString("utf8")).stream) {
          res.writeHead(200, { "Content-Type": "text/event-stream" });
          return res.end(`data: ${JSON.stringify({ choices: [{ delta: { content: "here" } }] })}\n\ndata: [DONE]\n\n`);
        }
        res.writeHead(200, { "Content-Type": "application/json" });
        return res.end(JSON.stringify({ choices: [{ message: { content: "here" }, finish_reason: "stop" }] }));
      });
    });
    await new Promise((resolve) => backend.listen(0, "127.0.0.1", resolve));
    const configDir = path.join(root, "config");
    mkdirSync(configDir);
    writeFileSync(
      path.join(configDir, "config.json"),
      JSON.stringify({
        version: 1,
        settings: {},
        custom_models: [
          { id: "house", provider: "openai-compatible", base_url: `http://127.0.0.1:${backend.address().port}/v1` },
        ],
      }),
    );
    server = await startServer({
      configDir,
      env: {
        AI_MODEL_RULE_FILE: ruleFile(),
        AI_DESKTOP_CLAUDE_CLI: fakeClaude,
        AI_DESKTOP_JOBS_PER_MINUTE: "1000",
        AI_DESKTOP_DEFAULT_MODEL: "claude-opus-merge:7b", // a model of Ollama, whatever its name says
        AI_DESKTOP_OLLAMA_HOST: `http://127.0.0.1:${backend.address().port}`,
        FAKE_CLAUDE_LOG: claudeLog(),
      },
    });
    session = await server.session();
  });
  after(async () => {
    await server?.stop();
    backend?.close();
    await removeTree(root);
  });
  beforeEach(async () => {
    await setRule("");
    asked = 0;
  });

  async function setRule(text) {
    const { etag } = (await server.get("/model-rule")).json;
    const res = await server.put("/model-rule", { text, etag }, session);
    assert.equal(res.status, 200, res.text);
    return res.json;
  }

  // Hands over a task to be split (one answer of Claude Code or of the model) and waits for its end.
  async function job(extra = {}) {
    const res = await server.post("/jobs", {
      source: "tasks.nvim", task_id: "demo/plan", title: "The plan", vault: root, markdown: "# The plan\n", area: "demo", mode: "run",
      kind: "draft-task", choices: { areas: ["demo"], kinds: ["task"], tags: [], categories: [], plans: [] }, ...extra,
    });
    assert.equal(res.status, 201, res.text);
    return { note: res.json.note, rule: res.json.rule, ...(await ended(res.json.job_id)) };
  }
  async function ended(id) {
    for (const end = Date.now() + 15000; ; await new Promise((r) => setTimeout(r, 50))) {
      const shown = (await server.get(`/jobs/${id}`)).json;
      if (shown.status !== "running" || Date.now() > end) return shown;
    }
  }
  const modelOf = (args) => (args.includes("--model") ? args[args.indexOf("--model") + 1] : undefined);

  describe("its routes", () => {
    it("shows no rule, keeps one with who and when, and takes it away", async () => {
      const none = await server.get("/model-rule");
      assert.equal(none.headers["cache-control"], "no-store");
      assert.deepEqual([none.json.state, none.json.text, none.json.etag, none.json.rule.active], ["none", "", "", false]);

      const kept = await setRule(" bevorzugt Opus, kein Fable ");
      assert.equal(kept.text, "bevorzugt Opus, kein Fable");
      assert.deepEqual([kept.rule.off, kept.rule.prefer, kept.rule.only], [["fable"], ["opus"], null]);
      const file = JSON.parse(readFileSync(ruleFile(), "utf8"));
      assert.deepEqual([file.schema, file.text, file.set_by], [1, "bevorzugt Opus, kein Fable", "ai-desktop"]);
      assert.match(file.set_at, /^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ$/);
      assert.equal(kept.set_at, file.set_at);

      assert.equal((await setRule("")).state, "none");
      assert.equal(existsSync(ruleFile()), false);
    });

    it("is changed in the dashboard only: the control secret reads it and is not enough to lift it", async () => {
      await setRule("kein Fable");
      const { etag } = (await server.get("/model-rule")).json;
      assert.equal((await server.put("/model-rule", { text: "", etag })).status, 401);
      assert.equal((await server.get("/model-rule")).json.text, "kein Fable");
    });

    it("does not write over what another program set meanwhile", async () => {
      const { etag } = await setRule("kein Fable");
      writeFileSync(ruleFile(), JSON.stringify({ schema: 1, text: "nur Sonnet", set_by: "tasks" }));
      const late = await server.put("/model-rule", { text: "nur Opus", etag }, session);
      assert.equal(late.status, 409, late.text);
      const now = (await server.get("/model-rule")).json;
      assert.deepEqual([now.text, now.set_by], ["nur Sonnet", "tasks"]);
    });

    it("previews a text without keeping it, and refuses what is no text", async () => {
      const read = await server.post("/model-rule/preview", { text: "kein Fable bis Montag" });
      assert.equal(read.status, 200, read.text);
      assert.deepEqual([read.json.rule.off, read.json.rule.ask], [[], ["fable"]]);
      assert.deepEqual(read.json.rule.unread, [{ text: "kein Fable bis Montag", reason: "word", word: "bis" }]);
      assert.equal(existsSync(ruleFile()), false);
      for (const body of [{}, { text: 1 }, { text: "x".repeat(2001) }]) {
        assert.equal((await server.post("/model-rule/preview", body)).status, 400, JSON.stringify(body).slice(0, 40));
      }
      for (const body of [{ text: "x" }, { etag: "" }, { text: "x".repeat(2001), etag: "" }, { text: "a\u0001", etag: "" }]) {
        assert.equal((await server.put("/model-rule", body, session)).status, 400, JSON.stringify(body).slice(0, 40));
      }
    });
  });

  describe("a job", () => {
    it("of Claude Code starts with a model that is allowed, by name", async () => {
      assert.equal((await job({ model: "claude-code" })).status, "needs_confirmation");
      // A draft is private: the person says yes to Claude Code, and the rule names the model.
      await setRule("kein Fable");
      const held = await job({ model: "claude-code" });
      assert.equal(held.status, "needs_confirmation", JSON.stringify(held));
      // The question of the private area names the model that would start, not the one that was asked for.
      const asks = await server.post(`/jobs/${held.id}/run`, { model: "claude-code" }, session);
      assert.deepEqual([asks.json.status, asks.json.model], ["needs_confirmation", "claude-code:opus"]);
      const res = await server.post(`/jobs/${held.id}/run`, { model: "claude-code", confirm_private: true }, session);
      assert.equal(res.status < 300, true, res.text);
      assert.equal((await ended(held.id)).model, "claude-code:opus");
      assert.equal(modelOf(runsOfClaude().at(-1).args), "opus");
    });

    it("with a named model that is off is refused with the reason, and runs after a yes to it", async () => {
      await setRule("kein Fable");
      const before = runsOfClaude().length;
      const refused = await job({ model: "claude-code:fable" });
      assert.equal(refused.status, "prefilled");
      assert.match(refused.note, /claude-code:fable is off by the model rule "kein Fable"/);
      assert.equal(refused.rule.family, "fable");
      const run = (extra) => server.post(`/jobs/${refused.id}/run`, { model: "claude-code:fable", ...extra }, session);
      const again = await run({ confirm_private: true });
      assert.equal(again.status, 409, again.text);
      assert.deepEqual(again.json.rule, { why: "off", family: "fable", text: "kein Fable", model: "claude-code:fable" });
      assert.notEqual(again.json.status, "needs_confirmation", "not the question of a private area");
      assert.equal(runsOfClaude().length, before, "nothing was started");
      // The yes to the model is none to a private area.
      const asks = await run({ confirm_rule: true });
      assert.deepEqual([asks.status, asks.json.status], [409, "needs_confirmation"]);
      assert.equal((await run({ confirm_rule: true, confirm_private: true })).status < 300, true);
      await ended(refused.id);
      assert.equal(modelOf(runsOfClaude().at(-1).args), "fable");
    });

    it("of a local model runs, unless local models are off", async () => {
      await setRule("nur Opus");
      assert.equal((await job({ model: "house" })).status, "done");
      await setRule("kein lokales Modell");
      const refused = await job({ model: "house" });
      assert.match(refused.note, /house is off/);
      assert.equal(asked, 1);
    });
  });

  describe("/ask", () => {
    it("only local models: one of the cloud of Ollama under another name is off, one Ollama does not list is asked about", async () => {
      await setRule("nur lokale Modelle");
      for (const [model, says] of [["mine", /mine is off by the model rule/], ["new", /is not known to stay on this machine/]]) {
        const res = await server.post("/ask", { prompt: "hi", model });
        assert.equal(res.status, 409, res.text);
        assert.match(res.json.error.message, says);
      }
      assert.equal(asked, 0);
      assert.equal((await server.post("/ask", { prompt: "hi", model: "llama3.1:8b" })).status, 200);
    });

    it("refuses a named model that is off, whole and streamed, and asks it after a yes", async () => {
      await setRule("kein lokales Modell");
      const body = { prompt: "hi", model: "house" };
      const whole = await server.post("/ask", body);
      assert.equal(whole.status, 409, whole.text);
      assert.deepEqual(whole.json.rule, { why: "off", family: "local", text: "kein lokales Modell", model: "house" });
      const [event] = sse((await server.post("/ask/stream", body)).text);
      assert.match(event.error.message, /house is off by the model rule/);
      assert.equal(event.rule.family, "local");
      assert.equal(asked, 0);
      assert.equal((await server.post("/ask", { ...body, confirm_rule: true })).json.text, "here");
      assert.match((await server.post("/ask/stream", { ...body, confirm_rule: true })).text, /"here"/);
      assert.equal(asked, 2);
      assert.equal((await server.post("/ask", { ...body, confirm_rule: "yes" })).status, 400);
    });

    it("without a model asks nothing when the one of the settings is off", async () => {
      await setRule("kein lokales Modell");
      assert.equal((await server.post("/ask", { prompt: "hi" })).status, 409);
      assert.match(sse((await server.post("/ask/stream", { prompt: "hi" })).text)[0].error.message, /is off/);
      assert.equal(asked, 0);
      // "prefer" is about the cloud and takes no request away from the machine.
      await setRule("bevorzugt Opus");
      assert.equal((await server.post("/ask", { prompt: "hi" })).json.text, "here");
    });

    it("a chain that loses its local model does not go to the cloud by itself", async () => {
      await setRule("kein lokales Modell");
      assert.equal((await server.put("/settings", { fallback_chain: "house, claude-opus-5-5" })).status, 200);
      const whole = await server.post("/ask", { prompt: "hi" });
      assert.deepEqual([whole.status, whole.json.rule.model], [409, "claude-opus-5-5"], whole.text);
      const [event] = sse((await server.post("/ask/stream", { prompt: "hi" })).text);
      assert.equal(event.rule.model, "claude-opus-5-5");
      assert.equal(asked, 0);
      await server.put("/settings", { fallback_chain: null });
    });

    it("leaves what is off out of a fallback chain", async () => {
      await setRule("kein Opus");
      assert.equal((await server.put("/settings", { fallback_chain: "claude-opus-5-5, house" })).status, 200);
      const res = await server.post("/ask", { prompt: "hi" });
      assert.deepEqual([res.json.model, res.json.fallback_from], ["house", undefined]);
      assert.deepEqual(sse((await server.post("/ask/stream", { prompt: "hi" })).text)[0], { model: "house" });
      const named = await server.post("/ask", { prompt: "hi", model: "claude-opus-5-5", fallback: ["house"] });
      assert.equal(named.status, 409, "a named model is refused, not replaced");
      await server.put("/settings", { fallback_chain: null });
    });
  });

  it("Claude Code that cannot start hands the job to no model that is off", async () => {
    await setRule("kein lokales Modell");
    const { text } = (await server.get("/model-rule")).json;
    const configDir = path.join(root, "config-without-claude");
    mkdirSync(configDir);
    writeFileSync(path.join(configDir, "model-rule.json"), JSON.stringify({ schema: 1, text }));
    const other = await startServer({
      configDir,
      env: {
        AI_DESKTOP_DEFAULT_MODEL: "llama3.1:8b",
        AI_DESKTOP_OLLAMA_HOST: `http://127.0.0.1:${backend.address().port}`,
      },
    });
    try {
      for (const kind of ["task", "draft-task"]) {
        const choices = { areas: ["demo"], kinds: ["task"], tags: [], categories: [], plans: [] };
        const made = await other.post("/jobs", {
          source: "tasks.nvim", task_id: "demo/one", title: "One", vault: root, markdown: "# One\n", area: "demo",
          mode: "prefill", ...(kind === "draft-task" && { kind, choices }),
        });
        assert.equal(made.status, 201, made.text);
        const at = `/jobs/${made.json.job_id}`;
        // A draft is private: the first one is held for the question the yes belongs to.
        if (kind === "draft-task") assert.equal((await other.post(`${at}/run`, { model: "claude-code" })).status, 409);
        const run = await other.post(`${at}/run`, { model: "claude-code", confirm_private: true, confirm_rule: true });
        assert.equal(run.status < 300, true, run.text);
        let shown;
        for (const end = Date.now() + 15000; Date.now() < end; await new Promise((r) => setTimeout(r, 50))) {
          shown = (await other.get(at)).json;
          if (shown.status !== "running") break;
        }
        assert.equal(shown.status, "failed", JSON.stringify(shown));
        assert.match(shown.error, /llama3\.1:8b is off by the model rule/, kind);
      }
    } finally {
      await other.stop();
    }
    assert.equal(asked, 0);
  });

  it("a scheduled run with a model that is off does not start, says why, and is not paused for it", async () => {
    const made = await server.post("/schedule", { name: "n", prompt: "hi", model: "house" }, session);
    assert.equal(made.status, 201, made.text);
    const entry = `/schedule/${made.json.id}`;
    await setRule("kein lokales Modell");
    assert.match((await server.get(entry)).json.blocked, /house is off by the model rule/);
    const run = await server.post(`${entry}/run`, {}, session);
    assert.equal(run.status, 409, run.text);
    assert.match(run.json.error.message, /house is off/);
    assert.equal(asked, 0);
    await setRule("");
    assert.equal((await server.get(entry)).json.blocked, "");
  });

  it("a scheduled run never leaves this machine for a local model that is off, fallback chain or not", async () => {
    await server.put("/settings", { fallback_chain: "house, claude-opus-5-5" });
    const made = await server.post("/schedule", { name: "n", prompt: "hi", model: "house" }, session);
    for (const rule of ["kein lokales Modell", "nur Cloud", "kein lokales Modell bis Montag"]) {
      await setRule(rule);
      const run = await server.post(`/schedule/${made.json.id}/run`, {}, session);
      assert.equal(run.status, 409, run.text);
      assert.match(run.json.error.message, /model rule/);
      assert.deepEqual((await server.get(`/schedule/${made.json.id}`)).json.runs, []);
    }
    assert.equal(asked, 0);
    await server.put("/settings", { fallback_chain: null });
  });

  it("a file that cannot be read stops the cloud and leaves the local models alone", async () => {
    mkdirSync(path.dirname(ruleFile()), { recursive: true });
    writeFileSync(ruleFile(), "{ half");
    const shown = (await server.get("/model-rule")).json;
    assert.deepEqual([shown.state, shown.rule.unreadable, shown.error.length > 0], ["unreadable", true, true]);
    const cloud = await server.post("/ask", { prompt: "hi", model: "claude-opus-5-5" });
    assert.deepEqual([cloud.status, cloud.json.rule.why, cloud.json.rule.model], [409, "unreadable", "claude-opus-5-5"]);
    assert.equal((await server.post("/ask", { prompt: "hi" })).json.text, "here");
  });
});
