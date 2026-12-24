// A private task goes to a model on this machine only. A model of the provider Ollama counts as one only while
// `ollama_host` names this machine: with the host on another machine the task is held for the person's yes, as for a
// cloud model (docs/JOBS.md, "Private areas").
import assert from "node:assert/strict";
import { describe, it } from "node:test";

import { startServer } from "./helpers/server.mjs";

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
