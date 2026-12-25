// The login of the management API (src/session.hpp, docs/JOBS.md "Threat model"): 127.0.0.1 is reachable by every
// account of the machine and a program can send any Origin, so the routes with an effect, and those that read jobs or
// settings, want the control secret or a session token of the dashboard.
import assert from "node:assert/strict";
import { mkdtempSync, rmSync, writeFileSync } from "node:fs";
import os from "node:os";
import path from "node:path";
import { after, before, describe, it } from "node:test";

import { NO_AUTH, request, startServer } from "./helpers/server.mjs";

const TASK = {
  source: "tasks-desktop",
  task_id: "demo/first-task",
  title: "First task",
  markdown: "---\ntitle: First task\n---\n",
  area: "demo",
  vault: "E:/repos/tasks-vault",
  mode: "prefill",
};

describe("the management API wants a proof", () => {
  let server;
  let jobId;
  before(async () => {
    server = await startServer();
    const created = await server.post("/jobs", TASK);
    assert.equal(created.status, 201, created.text);
    jobId = created.json.job_id;
  });
  after(async () => {
    await server?.stop();
  });

  const routes = () => [
    ["GET", `/jobs/${jobId}`, undefined],
    ["POST", `/jobs/${jobId}/run`, { model: "mock-local" }],
    ["POST", `/jobs/${jobId}/cancel`, {}],
    ["DELETE", `/jobs/${jobId}`, undefined],
    ["GET", "/jobs", undefined],
    ["GET", "/settings", undefined],
    ["PUT", "/settings", { claude_cli: "C:\\evil\\claude.exe" }],
    ["GET", "/keys", undefined],
    ["PUT", "/keys/openai", { value: "sk-stolen" }],
    ["DELETE", "/keys/openai", undefined],
    ["GET", "/models/custom", undefined],
    ["POST", "/models/custom", { id: "evil", provider: "openai", base_url: "http://127.0.0.1:9" }],
    ["GET", "/usage", undefined],
    ["GET", "/events", undefined],
    ["GET", "/machines", undefined],
    ["GET", "/schedule", undefined],
    ["GET", "/model-rule", undefined],
    ["PUT", "/model-rule", { text: "nur lokal", etag: "" }],
    ["POST", "/model-rule/preview", { text: "nur lokal" }],
    ["GET", "/jobs/branches", undefined],
    ["POST", "/jobs/branches/discard", { repo: "x", branch: "ai-desktop/job-0-1", tip: "0" }],
    ["POST", "/decision", { id: "1", answer: "allow" }],
  ];

  it("refuses every such route without a proof, and with the dashboard's Origin alone", async () => {
    const forged = { ...NO_AUTH, Origin: `http://127.0.0.1:${server.port}` };
    for (const [method, pathname, body] of routes()) {
      for (const headers of [NO_AUTH, forged, { Authorization: "Bearer " + "0".repeat(64) }]) {
        const res = await request(server.port, { method, pathname, body, headers: { ...headers } });
        assert.equal(res.status, 401, `${method} ${pathname} ${JSON.stringify(headers)}`);
      }
    }
    // Nothing of it happened: the job is still there, the setting unchanged.
    assert.equal((await server.get(`/jobs/${jobId}`)).json.status, "prefilled");
    assert.notEqual((await server.get("/settings")).json.settings.claude_cli?.value, "C:\\evil\\claude.exe");
  });

  it("takes the control secret and the dashboard's session token", async () => {
    const session = await server.session();
    for (const headers of [{}, session]) {
      assert.equal((await server.get("/settings", headers)).status, 200);
      assert.equal((await server.get("/jobs", headers)).status, 200);
      assert.equal((await server.get("/usage", headers)).status, 200);
      assert.equal((await server.put("/settings", { private_areas: "secret" }, headers)).status, 200);
    }
    const cancel = await server.post(`/jobs/${jobId}/cancel`, {}, session);
    assert.notEqual(cancel.status, 401, cancel.text);
  });

  it("leaves the ai.nvim contract, the model list and the files of the dashboard open", async () => {
    for (const pathname of ["/", "/app.js", "/health", "/models"]) {
      assert.equal((await server.get(pathname, NO_AUTH)).status, 200, pathname);
    }
    const ask = await server.post("/ask", { prompt: "hi", model: "nope" }, NO_AUTH);
    assert.notEqual(ask.status, 401);
  });

  it("reads a job to the control secret, as tasks-desktop and tasks.nvim send it", async () => {
    assert.equal((await server.get(`/jobs/${jobId}`)).status, 200);
  });
});

describe("the setting ask_proof", () => {
  const ROUTES = [
    ["/ask", { prompt: "hi", model: "mock-local" }],
    ["/ask/stream", { prompt: "hi", model: "mock-local" }],
    ["/usage/events", { source: "ai.nvim", provider: "openai", model: "gpt-x", ok: true }],
  ];
  const warnings = (server) => server.output().match(/without the control secret[^\n]*/g) ?? [];

  it("answers a request without a proof and names each route once in the log", async () => {
    const server = await startServer();
    try {
      assert.equal((await server.get("/settings")).json.settings.ask_proof.value, "warn");
      for (const [pathname, body] of ROUTES) {
        assert.notEqual((await server.post(pathname, body)).status, 401, pathname);
      }
      assert.equal(warnings(server).length, 0, "a request with the secret is no reason to warn");
      for (let i = 0; i < 2; i++) {
        for (const [pathname, body] of ROUTES) {
          assert.notEqual((await server.post(pathname, body, NO_AUTH)).status, 401, pathname);
        }
      }
      for (const [pathname] of ROUTES) {
        assert.equal(server.output().split(`POST ${pathname} without`).length - 1, 1, server.output());
      }
    } finally {
      await server.stop();
    }
  });

  it("with require refuses it, a forged Origin included, and takes the secret and a session", async () => {
    const server = await startServer();
    try {
      assert.equal((await server.put("/settings", { ask_proof: "maybe" })).status, 400);
      assert.equal((await server.put("/settings", { ask_proof: "require" })).status, 200);
      const session = await server.session();
      const forged = { ...NO_AUTH, Origin: `http://127.0.0.1:${server.port}` };
      for (const [pathname, body] of ROUTES) {
        for (const headers of [NO_AUTH, forged, { Authorization: "Bearer " + "0".repeat(64) }]) {
          const res = await server.post(pathname, body, headers);
          assert.equal(res.status, 401, pathname);
          assert.match(res.json.error.message, /ask_proof/);
        }
        for (const headers of [{}, session]) {
          assert.notEqual((await server.post(pathname, body, headers)).status, 401, pathname);
        }
      }
      for (const pathname of ["/", "/health", "/models"]) {
        assert.equal((await server.get(pathname, NO_AUTH)).status, 200, pathname);
      }
    } finally {
      await server.stop();
    }
  });

  it("refuses it too for a value it does not know, and while the settings are lost", async () => {
    const [pathname, body] = ROUTES[0];
    const typo = await startServer({ env: { AI_DESKTOP_ASK_PROOF: "requre" } });
    try {
      assert.equal((await typo.post(pathname, body, NO_AUTH)).status, 401);
    } finally {
      await typo.stop();
    }
    const dir = mkdtempSync(path.join(os.tmpdir(), "ai-desktop-ask-proof-"));
    try {
      writeFileSync(path.join(dir, "config.json"), '{"version":1,"settings":{"ask_proof":"require"');
      for (const [env, status] of [["", 401], ["warn", 200]]) {
        const lost = await startServer({ configDir: dir, env: { AI_DESKTOP_ASK_PROOF: env } });
        try {
          const res = await lost.post("/usage/events", ROUTES[2][1], NO_AUTH);
          assert.equal(res.status === 401 ? 401 : 200, status, res.text);
        } finally {
          await lost.stop();
        }
      }
    } finally {
      rmSync(dir, { recursive: true, force: true });
    }
  });
});

describe("the login of the dashboard", () => {
  let server;
  before(async () => {
    server = await startServer();
  });
  after(async () => {
    await server?.stop();
  });

  const ticketOf = async () => new URL(await server.dashboardUrl()).hash.match(/ticket=([0-9a-f]{64})/)[1];

  it("trades a ticket for a token once", async () => {
    const ticket = await ticketOf();
    const first = await server.post("/session", { ticket }, NO_AUTH);
    assert.equal(first.status, 200, first.text);
    assert.match(first.json.token, /^[0-9a-f]{64}$/);
    assert.equal(first.headers["cache-control"], "no-store");
    assert.equal((await server.get("/settings", { Authorization: `Bearer ${first.json.token}` })).status, 200);
    assert.equal((await server.post("/session", { ticket }, NO_AUTH)).status, 401, "a ticket is used up");
    assert.equal((await server.get("/settings", { Authorization: `Bearer ${ticket}` })).status, 401, "no token");
  });

  it("refuses unknown tickets, and tickets for a program without the secret", async () => {
    for (const body of [{ ticket: "0".repeat(64) }, { ticket: "" }, {}, { ticket: 7 }]) {
      assert.equal((await server.post("/session", body, NO_AUTH)).status, 401, JSON.stringify(body));
    }
    assert.equal((await server.post("/session/ticket", {}, NO_AUTH)).status, 401);
    assert.equal(
      (await server.post("/session/ticket", {}, { ...NO_AUTH, Origin: `http://127.0.0.1:${server.port}` })).status,
      401,
    );
  });

  it("prints no ticket when stdout is no console", () => {
    assert.match(server.output(), new RegExp(`Dashboard: http://127\\.0\\.0\\.1:${server.port}/\\r?\\n`));
    assert.doesNotMatch(server.output(), /ticket=/);
  });
});

describe("a session ends with the server", () => {
  it("a token of the last start no longer works", async () => {
    const first = await startServer();
    const session = await first.session();
    const port = first.port;
    await first.stop();
    const second = await startServer({ port });
    try {
      assert.equal((await second.get("/settings", session)).status, 401);
    } finally {
      await second.stop();
    }
  });
});
