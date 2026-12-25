// The profile of a project ("project" in /ask and /ask/stream) through the real binary, with a stand-in
// OpenAI-compatible endpoint that keeps what it was asked.
import assert from "node:assert/strict";
import { mkdirSync, mkdtempSync, readFileSync, rmSync, symlinkSync, writeFileSync } from "node:fs";
import http from "node:http";
import os from "node:os";
import path from "node:path";
import { after, before, describe, it } from "node:test";

import { startServer } from "./helpers/server.mjs";

const SECRET_LINE = "Always answer with the word pineapple.";

describe("project profile", () => {
  let backend;
  let server;
  let root;
  let project;
  let secretProject;
  const seen = [];

  before(async () => {
    backend = http.createServer((req, res) => {
      const chunks = [];
      req.on("data", (c) => chunks.push(c));
      req.on("end", () => {
        const body = chunks.length ? JSON.parse(Buffer.concat(chunks).toString("utf8")) : {};
        seen.push({ url: req.url, body });
        if (req.url === "/api/tags") {
          res.end(JSON.stringify({ models: [{ name: "steady" }] }));
        } else if (req.url === "/api/chat") {
          res.writeHead(200, { "Content-Type": "application/json" });
          res.end(JSON.stringify({ message: { content: "ok" }, done: true }) + "\n");
        } else if (body.stream) {
          res.writeHead(200, { "Content-Type": "text/event-stream" });
          res.end(`data: ${JSON.stringify({ choices: [{ delta: { content: "ok" } }] })}\n\ndata: [DONE]\n\n`);
        } else {
          res.writeHead(200, { "Content-Type": "application/json" });
          res.end(JSON.stringify({ choices: [{ message: { content: "ok" }, finish_reason: "stop" }], usage: {} }));
        }
      });
    });
    await new Promise((resolve) => backend.listen(0, "127.0.0.1", resolve));
    const origin = `http://127.0.0.1:${backend.address().port}`;
    root = mkdtempSync(path.join(os.tmpdir(), "ai-desktop-profile-"));
    project = path.join(root, "app");
    secretProject = path.join(root, "Kunde", "app");
    for (const dir of [project, secretProject]) {
      mkdirSync(dir, { recursive: true });
      writeFileSync(path.join(dir, "AGENTS.md"), SECRET_LINE);
    }
    server = await startServer({
      env: { AI_DESKTOP_PRIVATE_AREAS: "kunde", AI_DESKTOP_OLLAMA_HOST: origin, AI_DESKTOP_OPENAI_BASE_URL: origin },
    });
    const res = await server.post("/models/custom", {
      id: "steady",
      provider: "openai-compatible",
      base_url: `${origin}/v1`,
    });
    assert.ok(res.status < 300, res.text);
  });

  after(async () => {
    await server.stop();
    await new Promise((resolve) => backend.close(resolve));
    rmSync(root, { recursive: true, force: true });
  });

  it("puts the profile before the system text and names the files in the answer", async () => {
    seen.length = 0;
    const res = await server.post("/ask", { prompt: "hi", system: "Be brief.", model: "steady", project });
    assert.equal(res.status, 200, res.text);
    assert.deepEqual(res.json.profile, ["AGENTS.md"]);
    const system = seen[0].body.messages.find((m) => m.role === "system").content;
    assert.equal(system, `Project profile, from AGENTS.md:\n\n${SECRET_LINE}\n\nBe brief.`);
  });

  it("names them ahead of the text of a stream", async () => {
    const res = await server.post("/ask/stream", { prompt: "hi", model: "steady", project });
    assert.match(res.text, /^data: \{"profile":\["AGENTS\.md"\]\}\n\ndata: \{"delta":"ok"\}/);
  });

  it("writes the names to the usage log, never the text or the path", async () => {
    const log = readFileSync(path.join(server.configDir, "usage.jsonl"), "utf8");
    assert.equal(JSON.parse(log.trim().split("\n")[0]).profile, "AGENTS.md");
    assert.ok(!log.includes("pineapple"));
    assert.ok(!log.includes(path.basename(root)));
    const usage = await server.get("/usage");
    assert.equal(usage.json.events.at(-1).profile, "AGENTS.md");
  });

  it("wants a proof, and only for a request with a project", async () => {
    seen.length = 0;
    const none = { Authorization: "" };
    for (const route of ["/ask", "/ask/stream"]) {
      const res = await server.post(route, { prompt: "hi", model: "steady", project }, none);
      assert.equal(res.status, 401, res.text);
    }
    assert.equal(seen.length, 0);
    const plain = await server.post("/ask", { prompt: "hi", model: "steady" }, none);
    assert.equal(plain.status, 200, plain.text);
    assert.equal(plain.json.profile, undefined);
  });

  it("keeps the profile of a private area away from cloud models", async () => {
    seen.length = 0;
    const cloud = { prompt: "hi", model: "gpt-4o", project: secretProject };
    for (const body of [cloud, { ...cloud, model: "steady", fallback: ["gpt-4o"] }]) {
      for (const route of ["/ask", "/ask/stream"]) {
        const res = await server.post(route, body);
        assert.equal(res.status, 403, res.text);
        assert.match(res.json.error.message, /private area/);
      }
    }
    assert.deepEqual(seen.filter((s) => s.url !== "/api/tags"), []); // Ollama is asked for its list only
    const local = await server.post("/ask", { prompt: "hi", model: "steady", project: secretProject });
    assert.equal(local.status, 200, local.text);
  });

  it("asks Ollama to refuse a prompt it would cut, since that would drop the profile", async () => {
    seen.length = 0;
    await server.post("/ask", { prompt: "hi", model: "llama3", project });
    await server.post("/ask/stream", { prompt: "hi", model: "llama3", project });
    await server.post("/ask", { prompt: "hi", model: "llama3" });
    const asked = seen.filter((s) => s.url.startsWith("/api/") && s.body.model === "llama3" && "stream" in s.body);
    assert.deepEqual(asked.map((s) => s.body.truncate), [false, false, undefined]);
  });

  it("refuses a link that leads out of the project", async (t) => {
    const outside = path.join(root, "outside");
    mkdirSync(outside);
    writeFileSync(path.join(outside, "secret.txt"), SECRET_LINE);
    const ask = async (name, link) => {
      const dir = path.join(root, name);
      mkdirSync(dir);
      link(path.join(dir, "AGENTS.md"));
      seen.length = 0;
      const res = await server.post("/ask", { prompt: "hi", model: "steady", project: dir });
      assert.equal(res.status, 400, `${name}: ${res.text}`);
      assert.match(res.json.error.message, /leads out of the project/, name);
      assert.equal(seen.length, 0);
    };
    // A junction needs no right on Windows; elsewhere it is a symbolic link to a folder.
    await ask("junction", (at) => symlinkSync(outside, at, "junction"));
    try {
      symlinkSync(path.join(outside, "secret.txt"), path.join(outside, "may-link"));
    } catch (error) {
      t.diagnostic(`n/a  no symbolic link to a file: ${error.code}`);
      return;
    }
    await ask("symlink", (at) => symlinkSync(path.join(outside, "secret.txt"), at, "file"));
  });

  it("knows a private area behind a link to the project", async () => {
    const alias = path.join(root, "harmless");
    symlinkSync(path.join(root, "Kunde"), alias, "junction");
    seen.length = 0;
    const res = await server.post("/ask", { prompt: "hi", model: "gpt-4o", project: path.join(alias, "app") });
    assert.equal(res.status, 403, res.text);
    assert.equal(seen.length, 0);
  });

  it("answers 400 for a project it cannot use", async () => {
    const empty = path.join(root, "empty");
    mkdirSync(empty);
    for (const [value, message] of [
      [7, /'project' must be a string/],
      ["app", /absolute path/],
      [path.join(root, "none"), /not a folder/],
      [empty, /no profile/],
    ]) {
      const res = await server.post("/ask", { prompt: "hi", model: "steady", project: value });
      assert.equal(res.status, 400, res.text);
      assert.match(res.json.error.message, message);
    }
  });
});
