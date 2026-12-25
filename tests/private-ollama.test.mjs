// A private task goes to a model on this machine only. A model of the provider Ollama counts as one only while
// `ollama_host` names this machine: with the host on another machine the task is held for the person's yes, as for a
// cloud model (docs/JOBS.md, "Private areas").
import assert from "node:assert/strict";
import { copyFileSync, existsSync, mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import http from "node:http";
import os from "node:os";
import path from "node:path";
import { afterEach, beforeEach, describe, it } from "node:test";

import { binaryPath, startServer } from "./helpers/server.mjs";

const exe = process.platform === "win32" ? ".exe" : "";
const fakeClaude = path.join(path.dirname(binaryPath()), `fake_claude${exe}`);
const fakeTasks = path.join(path.dirname(binaryPath()), `fake_tasks${exe}`);

const TASK = {
  source: "tasks-desktop",
  task_id: "demo/first-task",
  title: "First task",
  markdown: "---\ntitle: First task\n---\n",
  area: "demo",
  vault: "E:/repos/tasks-vault",
  mode: "run",
  private: true,
  model: "llama3.1:8b",
};

// `ollama_host` with the port of an Ollama that has the model of the task.
async function withModel(address, host) {
  const listener = http.createServer((req, res) => res.end(JSON.stringify({ models: [{ name: TASK.model }], response: "ok", done: true })));
  await new Promise((resolve, reject) => listener.once("error", reject).listen(0, address, resolve));
  try {
    return await post(`${host}:${listener.address().port}`);
  } finally {
    listener.closeAllConnections();
    await new Promise((resolve) => listener.close(resolve));
  }
}

async function post(host) {
  const server = await startServer({ env: { AI_DESKTOP_OLLAMA_HOST: host, AI_DESKTOP_JOBS_PER_MINUTE: "1000" } });
  try {
    const res = await server.post("/jobs", TASK);
    assert.equal(res.status, 201, res.text);
    return res.json;
  } finally {
    await server.stop();
  }
}

// split-plan asks the tasks command for its brief first; the stand-in holds it until `gate` is there, so a test can change
// something between the start of the run and the moment its text goes out.
describe("what changes while a job reads its brief", { skip: !existsSync(fakeTasks) && "build the test doubles first" }, () => {
  const REMOTE = "http://192.0.2.10:11434"; // TEST-NET: nobody answers there
  let root;
  let config;
  let ollama;
  let server;

  beforeEach(async () => {
    root = mkdtempSync(path.join(os.tmpdir(), "ai-desktop-moved-"));
    config = path.join(root, "config", "config.json");
    const tasks = path.join(root, `tasks${exe}`);
    mkdirSync(path.dirname(config));
    copyFileSync(fakeTasks, tasks);
    // An Ollama of this machine that keeps the prompts it is sent.
    const prompts = [];
    const state = { tags: undefined, models: [{ name: TASK.model }, { name: "mine" }] };
    const listener = http.createServer((req, res) => {
      const chunks = [];
      req.on("data", (c) => chunks.push(c));
      req.on("end", async () => {
        if (req.url === "/api/tags") await state.tags?.(res);
        if (res.writableEnded) return undefined;
        if (req.url === "/api/tags") return res.end(JSON.stringify({ models: state.models }));
        if (req.url === "/api/generate") prompts.push(JSON.parse(Buffer.concat(chunks).toString("utf8")).prompt);
        return res.end(JSON.stringify({ response: "ok", done: true }));
      });
    });
    await new Promise((resolve) => listener.listen(0, "127.0.0.1", resolve));
    ollama = { host: `http://127.0.0.1:${listener.address().port}`, prompts, state, close: () => new Promise((r) => listener.close(r)) };
    writeFileSync(config, JSON.stringify({ version: 1, settings: { ollama_host: ollama.host } }));
    await start();
  });
  async function start(env = {}) {
    server = await startServer({
      configDir: path.dirname(config),
      env: {
        AI_DESKTOP_OLLAMA_HOST: "",
        AI_DESKTOP_TASKS_CLI: path.join(root, `tasks${exe}`),
        AI_DESKTOP_CLAUDE_CLI: fakeClaude,
        FAKE_CLAUDE_LOG: path.join(root, "claude.log"),
        FAKE_TASKS_BRIEF_LOG: path.join(root, "briefs.log"),
        FAKE_TASKS_BRIEF_WAIT: path.join(root, "gate"),
        ...env,
      },
    });
  }
  afterEach(async () => {
    await server?.stop();
    await ollama?.close();
    rmSync(root, { recursive: true, force: true });
  });

  async function until(done, what) {
    for (const end = Date.now() + 15000; ; await new Promise((r) => setTimeout(r, 50))) {
      const value = await done();
      if (value) return value;
      assert.ok(Date.now() < end, what);
    }
  }

  // A job that runs and waits for its brief.
  async function waiting(over) {
    const res = await server.post("/jobs", { ...TASK, vault: root, kind: "split-plan", ...over });
    assert.equal(res.status, 201, res.text);
    assert.equal(res.json.status, "running", res.text);
    await until(() => existsSync(path.join(root, "briefs.log")), "the run asked for its brief");
    return res.json.job_id;
  }

  async function set(settings) {
    const res = await server.put("/settings", settings);
    assert.equal(res.status, 200, res.text);
  }

  const open = () => writeFileSync(path.join(root, "gate"), "");
  const ended = (id) =>
    until(async () => {
      const { json } = await server.get(`/jobs/${id}`);
      return json.status !== "running" && json;
    }, "the run ended");

  async function sendsNothing(id, model) {
    const job = await ended(id);
    assert.equal(job.status, "failed", JSON.stringify(job));
    assert.equal(job.error, `the job is private and ${model} is not local: nothing was sent`);
    assert.deepEqual(ollama.prompts, []);
    assert.ok(!existsSync(path.join(root, "claude.log")), "Claude Code did not start");
  }

  it("ollama_host names another machine: a private job sends nothing", async () => {
    const id = await waiting();
    await set({ ollama_host: REMOTE });
    open();
    await sendsNothing(id, TASK.model);
  });

  // The name says nothing: only Ollama knows that it passes this one on ("remote_host").
  it("a model of the cloud of Ollama under another name: held, and not taken for the open tasks", async () => {
    ollama.state.models = [{ name: "mine:latest", remote_host: "https://ollama.com:443", remote_model: "glm-4.6" }, { name: TASK.model }];
    open();
    for (const model of ["mine", "mine:latest", "library/mine", "registry.ollama.ai/library/mine:latest", "glm-4.6:cloud"]) {
      const held = await server.post("/jobs", { ...TASK, vault: root, model });
      assert.equal(held.json.status, "needs_confirmation", `${model}: ${held.text}`);
      const session = await server.session();
      const entry = await server.post("/schedule", { name: "n", prompt: "p", model, source: "open_tasks" }, session);
      assert.deepEqual([entry.status, /is not local/.test(entry.text)], [400, true], `${model}: ${entry.text}`);
    }
    assert.deepEqual(ollama.prompts, []);
    assert.equal((await ended((await server.post("/jobs", { ...TASK, vault: root })).json.job_id)).status, "done");
  });

  it("a model that became one of the cloud a moment ago is held: Ollama is asked at that moment", async () => {
    open();
    const run = async () => (await server.post("/jobs", { ...TASK, vault: root, model: "mine" })).json;
    assert.equal((await ended((await run()).job_id)).status, "done");
    ollama.state.models = [{ name: "mine:latest", remote_host: "https://ollama.com:443" }];
    assert.equal((await run()).status, "needs_confirmation");
    assert.equal(ollama.prompts.length, 1);
  });

  // Nobody knows where the model runs then, which is no reason to believe that it runs here.
  it("Ollama does not say where the model runs: a private job is held, nothing scheduled goes out", async () => {
    open();
    const session = await server.session();
    const fail = (res) => {
      res.statusCode = 500;
      res.end("{}");
    };
    const cases = [
      ["an error", (res) => fail(res), "mine"],
      ["no answer in time", () => new Promise(() => {}), "mine"],
      ["no such model in the list", undefined, "new"],
    ];
    for (const [what, tags, model] of cases) {
      ollama.state.tags = tags;
      const held = await server.post("/jobs", { ...TASK, vault: root, model });
      assert.equal(held.json.status, "needs_confirmation", `${what}: ${held.text}`);
      assert.match(held.json.note, /is not known to stay on this machine/, what);
      const entry = await server.post("/schedule", { name: "n", prompt: "p", model, source: "open_tasks" }, session);
      assert.deepEqual([entry.status, /is not known to stay/.test(entry.text)], [400, true], `${what}: ${entry.text}`);
    }
    assert.deepEqual(ollama.prompts, []);
  });

  it("a slow Ollama is waited for: its answer after two seconds still counts", async () => {
    open();
    ollama.state.tags = () => new Promise((resolve) => setTimeout(resolve, 2000));
    const taken = await server.post("/jobs", { ...TASK, vault: root });
    assert.equal(taken.json.status, "running", taken.text);
  });

  it("a yes is one to the model the question named, and to no other", async () => {
    open();
    ollama.state.models = [{ name: "mine", remote_host: "https://ollama.com" }, { name: "other", remote_host: "https://ollama.com" }];
    const { job_id: id } = (await server.post("/jobs", { ...TASK, vault: root, model: "mine" })).json;
    const answer = (body) => server.post(`/jobs/${id}/run`, body);
    const moved = await answer({ model: "other", confirm_private: true });
    assert.deepEqual([moved.status, moved.json.status, moved.json.model], [409, "needs_confirmation", "other"], moved.text);
    assert.deepEqual(ollama.prompts, []);
    // The answer names no model: the one of the question runs, not the default one.
    assert.equal((await answer({ confirm_private: true })).status, 200);
    const job = await ended(id);
    assert.deepEqual([job.status, job.model, ollama.prompts.length], ["done", "other", 1]);
    // It was one to that run: the next one asks again.
    assert.equal((await answer({ model: "other", confirm_private: true })).status, 409);
  });

  it("the model became one of the cloud while the job read its brief: nothing is sent", async () => {
    const id = await waiting({ model: "mine" });
    ollama.state.models = [{ name: "mine:latest", remote_host: "https://ollama.com:443" }];
    open();
    await sendsNothing(id, "mine");
  });

  it("the area became private: a job that was open sends nothing to a model elsewhere", async () => {
    await set({ ollama_host: REMOTE });
    const id = await waiting({ private: false });
    await set({ private_areas: "demo" });
    open();
    await sendsNothing(id, TASK.model);
  });

  it("the area became private: Claude Code does not start either", async () => {
    const id = await waiting({ private: false, model: "claude-code" });
    await set({ private_areas: "demo" });
    open();
    await sendsNothing(id, "claude-code");
  });

  it("the person deleted the job: its text goes nowhere, not even to this machine", async () => {
    const id = await waiting();
    const gone = await server.del(`/jobs/${id}`);
    assert.ok(gone.status < 300, gone.text);
    open();
    await new Promise((r) => setTimeout(r, 1000)); // the deleted run, let go, has gone past its brief by then
    const next = await server.post("/jobs", { ...TASK, vault: root, kind: "split-plan" });
    assert.equal((await ended(next.json.job_id)).status, "done");
    assert.equal(ollama.prompts.length, 1, "only the job that is still there");
    assert.ok(ollama.prompts[0].includes(next.json.job_id) && !ollama.prompts[0].includes(id), ollama.prompts[0]);
  });

  it("the person deleted the job while ai-desktop looked for a model instead of Claude Code: nothing goes out", async () => {
    // Without Claude Code the job is answered once by the default model, and Ollama is asked first which one that is.
    await server.stop();
    writeFileSync(config, JSON.stringify({ version: 1, settings: { ollama_host: "http://127.0.0.1:1" } }));
    await start({ AI_DESKTOP_CLAUDE_CLI: path.join(root, "no-claude") });
    const held = new Promise((asked) => {
      ollama.state.tags = () => new Promise((release) => asked(release));
    });
    await set({ ollama_host: ollama.host }); // its models are not known yet
    const res = await server.post("/jobs", { ...TASK, vault: root, private: false, model: "claude-code" });
    assert.equal(res.json.status, "running", res.text);
    const release = await held;
    ollama.state.tags = undefined;
    const gone = await server.del(`/jobs/${res.json.job_id}`);
    assert.ok(gone.status < 300, gone.text);
    release();
    await new Promise((r) => setTimeout(r, 1000)); // long enough for the deleted run to send, if it did
    assert.deepEqual(ollama.prompts, []);
  });

  it("a person's yes lasts: the confirmed run goes out", async () => {
    await set({ private_areas: "demo" });
    const res = await server.post("/jobs", { ...TASK, vault: root, kind: "split-plan", model: "claude-code" });
    assert.equal(res.json.status, "needs_confirmation", res.text);
    open();
    const yes = await server.post(`/jobs/${res.json.job_id}/run`, { confirm_private: true });
    assert.ok(yes.status < 300, yes.text);
    assert.equal((await ended(res.json.job_id)).status, "done");
    assert.ok(existsSync(path.join(root, "claude.log")), "Claude Code got the text");
  });
});

describe("a private job on an Ollama model", () => {
  it("is held when ollama_host is another machine, an unreadable value or 0.0.0.0", async () => {
    for (const host of ["http://192.0.2.10:11434", "box1.example:11434", "http://0.0.0.0:11434", "http://127.evil.example:11434", "http://127.0.0.1:x@other.example:11434"]) {
      assert.equal((await post(host)).status, "needs_confirmation", host);
    }
  });

  it("runs without a question when ollama_host is this machine", async () => {
    for (const [address, host] of [["127.0.0.1", "http://127.0.0.1"], ["localhost", "LOCALHOST"]]) {
      assert.notEqual((await withModel(address, host)).status, "needs_confirmation", host);
    }
  });

  it("is held on claude-code, whatever the prefixes of the cloud models say", async () => {
    const server = await startServer({ env: { AI_DESKTOP_PREFIXES_CLAUDE: "other-" } });
    try {
      const res = await server.post("/jobs", { ...TASK, model: "claude-code" });
      assert.equal(res.json.status, "needs_confirmation", res.text);
    } finally {
      await server.stop();
    }
  });
});
