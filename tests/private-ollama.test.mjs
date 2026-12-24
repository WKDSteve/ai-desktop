// A private task goes to a model on this machine only. A model of the provider Ollama counts as one only while
// `ollama_host` names this machine: with the host on another machine the task is held for the person's yes, as for a
// cloud model (docs/JOBS.md, "Private areas").
import assert from "node:assert/strict";
import { copyFileSync, existsSync, mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import os from "node:os";
import path from "node:path";
import { describe, it } from "node:test";

import { binaryPath, startServer } from "./helpers/server.mjs";

const exe = process.platform === "win32" ? ".exe" : "";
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

describe("a private job whose Ollama moves to another machine while it runs", { skip: !existsSync(fakeTasks) && "build the test doubles first" }, () => {
  it("sends nothing: what was local at the start is judged again before the text goes out", async () => {
    const root = mkdtempSync(path.join(os.tmpdir(), "ai-desktop-moved-"));
    const configDir = path.join(root, "config");
    const gate = path.join(root, "gate");
    const briefs = path.join(root, "briefs.log");
    const tasks = path.join(root, `tasks${exe}`);
    mkdirSync(configDir);
    copyFileSync(fakeTasks, tasks);
    writeFileSync(path.join(configDir, "config.json"), JSON.stringify({ version: 1, settings: { ollama_host: "http://127.0.0.1:1" } }));
    const server = await startServer({
      configDir,
      env: { AI_DESKTOP_OLLAMA_HOST: "", AI_DESKTOP_TASKS_CLI: tasks, FAKE_TASKS_BRIEF_LOG: briefs, FAKE_TASKS_BRIEF_WAIT: gate },
    });
    try {
      // split-plan asks the tasks command for its brief first, which waits for the gate.
      const res = await server.post("/jobs", { ...TASK, vault: root, kind: "split-plan" });
      assert.equal(res.status, 201, res.text);
      assert.equal(res.json.status, "running", "local when it starts");
      const until = async (done, what) => {
        for (const end = Date.now() + 15000; ; await new Promise((r) => setTimeout(r, 50))) {
          const value = await done();
          if (value) return value;
          assert.ok(Date.now() < end, what);
        }
      };
      await until(() => existsSync(briefs), "the run asked for its brief");
      const put = await server.put("/settings", { ollama_host: "http://192.0.2.10:11434" });
      assert.equal(put.status, 200, put.text);
      writeFileSync(gate, "");
      const job = await until(async () => {
        const { json } = await server.get(`/jobs/${res.json.job_id}`);
        return json.status !== "running" && json;
      }, "the run ended");
      assert.equal(job.status, "failed", JSON.stringify(job));
      assert.match(job.error, /is private and llama3\.1:8b is no longer local: nothing was sent/);
    } finally {
      await server.stop();
      rmSync(root, { recursive: true, force: true });
    }
  });
});

describe("a private job on an Ollama model", () => {
  it("is held when ollama_host is another machine, an unreadable value or 0.0.0.0", async () => {
    for (const host of ["http://192.0.2.10:11434", "box1.example:11434", "http://0.0.0.0:11434", "http://127.evil.example:11434", "http://127.0.0.1:x@other.example:11434"]) {
      assert.equal((await post(host)).status, "needs_confirmation", host);
    }
  });

  it("runs without a question when ollama_host is this machine", async () => {
    for (const host of ["http://127.0.0.1:1", "LOCALHOST:1", "http://[::1]:1"]) {
      assert.notEqual((await post(host)).status, "needs_confirmation", host);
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
