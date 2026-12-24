// A job of the kind path-xp (docs/JOBS.md "XP and rewards of a learning path"): the text of a path, the numbers of its
// points and its levels go in, checked XP and rewards come out (`draft` of the job, schema tasks-path-xp/1). It is
// private only when its area is or the caller says so. Claude Code (fake_claude) answers once with every tool refused; a
// local model (a mock) answers the same prompt. Nothing starts the real Claude Code.
import assert from "node:assert/strict";
import { existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import http from "node:http";
import os from "node:os";
import path from "node:path";
import { after, before, describe, it } from "node:test";

import { binaryPath, startServer } from "./helpers/server.mjs";

const exe = process.platform === "win32" ? ".exe" : "";
const fakeClaude = path.join(path.dirname(binaryPath()), `fake_claude${exe}`);

function startMock(reply) {
  const seen = [];
  const server = http.createServer((req, res) => {
    const chunks = [];
    req.on("data", (c) => chunks.push(c));
    req.on("end", () => {
      seen.push(JSON.parse(Buffer.concat(chunks).toString("utf8") || "{}"));
      res.writeHead(200, { "Content-Type": "text/event-stream" });
      res.write(`data: ${JSON.stringify({ choices: [{ delta: { content: reply() } }] })}\n\n`);
      res.end("data: [DONE]\n\n");
    });
  });
  return new Promise((resolve) =>
    server.listen(0, "127.0.0.1", () => resolve({ port: server.address().port, seen, close: () => new Promise((r) => server.close(r)) })),
  );
}

describe("a job of the kind path-xp", { skip: !existsSync(fakeClaude) && "build the test doubles first" }, () => {
  let root;
  let server;
  let mock;
  let answer = "";

  before(async () => {
    root = mkdtempSync(path.join(os.tmpdir(), "ai-desktop-path-xp-"));
    mock = await startMock(() => answer);
    const configDir = path.join(root, "config");
    mkdirSync(configDir);
    writeFileSync(
      path.join(configDir, "config.json"),
      JSON.stringify({
        version: 1,
        settings: { private_areas: "Secret" },
        custom_models: [{ id: "mock-local", provider: "openai-compatible", base_url: `http://127.0.0.1:${mock.port}/v1` }],
      }),
    );
    server = await startServer({
      configDir,
      env: {
        AI_DESKTOP_CLAUDE_CLI: fakeClaude,
        AI_DESKTOP_JOBS_PER_MINUTE: "1000",
        FAKE_CLAUDE_LOG: path.join(root, "claude.log"),
      },
    });
  });
  after(async () => {
    await server?.stop();
    await mock?.close();
    rmSync(root, { recursive: true, force: true });
  });

  const calls = () => {
    const file = path.join(root, "claude.log");
    return existsSync(file) ? readFileSync(file, "utf8").trim().split("\n").filter(Boolean).map((l) => JSON.parse(l)) : [];
  };
  const auth = () => ({
    Authorization: `Bearer ${readFileSync(path.join(server.configDir, "control.secret"), "utf8").trim()}`,
  });
  const body = (extra = {}) => ({
    source: "tasks-desktop",
    task_id: "demo/rust-lernen",
    title: "Rust lernen",
    markdown: "Ziel: Rust\n\n1. Ownership\n2. Borrowing\n",
    vault: path.join(root, "tasks-vault"),
    area: "demo",
    mode: "run",
    kind: "path-xp",
    choices: { points: ["1", "2"], levels: ["1", "done"] },
    ...extra,
  });
  async function until(id) {
    const deadline = Date.now() + 15000;
    for (;;) {
      const job = (await server.get(`/jobs/${id}`)).json;
      if (job.status !== "running" || Date.now() > deadline) return job;
      await new Promise((r) => setTimeout(r, 100));
    }
  }

  it("Claude Code answers once without tools, in an empty folder; the answer is checked", async () => {
    const res = await server.post("/jobs", body(), auth());
    assert.equal(res.status, 201, res.text);
    assert.equal(res.json.private, false);
    const job = await until(res.json.job_id);
    assert.equal(job.status, "done", JSON.stringify(job));
    assert.equal(job.runner, "claude-code");
    assert.match(job.note, /XP and rewards: one answer, no tools/);
    assert.deepEqual(job.draft, {
      schema: "tasks-path-xp/1",
      points: [{ point: "1", xp: 15, why: "Ein kurzer Einstieg." }],
      rewards: [{ level: "1", reward: "Ein Eis" }],
      dropped: ["point 2: not one that was asked for"],
    });
    const call = calls().at(-1);
    assert.equal(path.basename(call.cwd), "draft-work");
    assert.ok(!call.args.includes("--allowedTools") && !call.args.includes("--add-dir"));
    for (const tool of ["Bash", "Read", "Write", "WebFetch"]) assert.ok(call.args.includes(tool), tool);
    assert.ok(call.args.some((a) => /You judge how hard/.test(a)), "its own system text, not a draft's");
    assert.match(call.prompt, /~~~~text\nZiel: Rust/);
  });

  it("a private path waits for a yes, by the area or by the word of the caller; nothing is sent before", async () => {
    const before = calls().length;
    for (const extra of [{ area: "Secret", task_id: "Secret/x" }, { private: true }]) {
      const res = await server.post("/jobs", body(extra), auth());
      assert.equal(res.status, 201, res.text);
      assert.deepEqual([res.json.private, res.json.status], [true, "needs_confirmation"]);
      const blind = await server.post(`/jobs/${res.json.job_id}/run`, {}, auth());
      assert.equal(blind.status, 409);
      assert.equal(calls().length, before);
    }
  });

  it("a private path runs at once on a local model; an answer without a value says why", async () => {
    answer = '<!-- xp:begin -->\n{"points": [{"point": 2, "xp": "20", "why": "Neu."}, {"point": "1", "xp": -5}]}\n<!-- xp:end -->';
    const res = await server.post("/jobs", body({ private: true, model: "mock-local" }), auth());
    assert.equal(res.json.status, "running", res.text);
    const job = await until(res.json.job_id);
    assert.deepEqual(job.draft.points, [{ point: "2", xp: 20, why: "Neu." }]);
    assert.deepEqual([job.draft.rewards, job.draft.dropped.length], [[], 1]);

    answer = "I cannot help with that.";
    const none = await until((await server.post("/jobs", body({ model: "mock-local" }), auth())).json.job_id);
    assert.equal(none.status, "done");
    assert.equal(none.draft, undefined);
    assert.match(none.draft_error, /no XP block/);
  });

  it("refuses a job without choices, and the choices of another kind", async () => {
    const none = body();
    delete none.choices;
    assert.equal((await server.post("/jobs", none, auth())).status, 400);
    assert.equal((await server.post("/jobs", body({ choices: { points: ["1"], count: 3 } }), auth())).status, 400);
    assert.equal((await server.post("/jobs", body({ kind: "handoff" }), auth())).status, 400);
  });
});
