// The fallback chain of the ModelRouter through the real binary. Two stand-in OpenAI-compatible endpoints play the
// backends (no API key anywhere): "flaky" always answers 503, "steady" answers. Custom models point at them.
import assert from "node:assert/strict";
import { mkdtempSync, rmSync, writeFileSync } from "node:fs";
import http from "node:http";
import os from "node:os";
import path from "node:path";
import { after, before, describe, it } from "node:test";

import { startServer } from "./helpers/server.mjs";

function startBackend({ fail, tag }) {
  const seen = [];
  const server = http.createServer((req, res) => {
    const chunks = [];
    req.on("data", (c) => chunks.push(c));
    req.on("end", () => {
      const body = chunks.length ? JSON.parse(Buffer.concat(chunks).toString("utf8")) : {};
      seen.push(body);
      if (fail) {
        res.writeHead(503, { "Content-Type": "application/json" });
        res.end(JSON.stringify({ error: { message: `${tag} is down` } }));
        return;
      }
      if (body.stream) {
        res.writeHead(200, { "Content-Type": "text/event-stream" });
        res.write(`data: ${JSON.stringify({ choices: [{ delta: { content: tag } }] })}\n\n`);
        res.end("data: [DONE]\n\n");
        return;
      }
      res.writeHead(200, { "Content-Type": "application/json" });
      res.end(
        JSON.stringify({
          choices: [{ message: { content: `answer:${tag}` }, finish_reason: "stop" }],
          usage: { prompt_tokens: 1, completion_tokens: 1 },
        }),
      );
    });
  });
  return new Promise((resolve) =>
    server.listen(0, "127.0.0.1", () =>
      resolve({ port: server.address().port, seen, close: () => new Promise((r) => server.close(r)) }),
    ),
  );
}

const sse = (text) => [...text.matchAll(/^data: (.*)$/gm)].map((m) => m[1]).filter((d) => d !== "[DONE]").map((d) => JSON.parse(d));

describe("fallback chain", () => {
  let flaky;
  let steady;
  let server;
  let configDir;

  before(async () => {
    flaky = await startBackend({ fail: true, tag: "flaky" });
    steady = await startBackend({ fail: false, tag: "steady" });
    configDir = mkdtempSync(path.join(os.tmpdir(), "ai-desktop-fallback-"));
    writeFileSync(
      path.join(configDir, "config.json"),
      JSON.stringify({
        version: 1,
        settings: {},
        custom_models: [
          { id: "flaky", provider: "openai-compatible", base_url: `http://127.0.0.1:${flaky.port}/v1` },
          { id: "steady", provider: "openai-compatible", base_url: `http://127.0.0.1:${steady.port}/v1` },
        ],
      }),
    );
    server = await startServer({ configDir });
  });

  after(async () => {
    await server.stop();
    await flaky.close();
    await steady.close();
    rmSync(configDir, { recursive: true, force: true });
  });

  it("answers a named model alone: no silent switch without a fallback list", async () => {
    flaky.seen.length = 0;
    steady.seen.length = 0;
    const res = await server.post("/ask", { prompt: "hi", model: "flaky" });
    assert.equal(res.status, 502, res.text);
    assert.equal(steady.seen.length, 0);
    assert.equal(res.json.model, undefined);
    const health = await server.get("/health");
    assert.deepEqual(health.json.fallback.cooling, []);
  });

  it("falls back along the request's own list, names the model that answered and the one that failed", async () => {
    flaky.seen.length = 0;
    steady.seen.length = 0;
    const res = await server.post("/ask", { prompt: "hi", model: "flaky", fallback: ["steady"] });
    assert.equal(res.status, 200, res.text);
    assert.equal(res.json.text, "answer:steady");
    assert.equal(res.json.model, "steady");
    assert.deepEqual(res.json.fallback_from, [{ model: "flaky", error_kind: "backend_error" }]);
    assert.equal(flaky.seen.length, 1);
    assert.equal(steady.seen.length, 1);
  });

  it("shows the switch in the usage log and the cooldown in /health", async () => {
    const usage = await server.get("/usage");
    const last = usage.json.events.find((e) => e.fallback_from);
    assert.equal(last.model, "steady");
    assert.equal(last.ok, true);
    assert.equal(last.fallback_from, "flaky");
    const health = await server.get("/health");
    assert.equal(health.json.fallback.cooldown_s, 30);
    assert.equal(health.json.fallback.cooling.length, 1);
    assert.equal(health.json.fallback.cooling[0].model, "flaky");
    assert.equal(health.json.fallback.cooling[0].failures, 1);
    assert.ok(health.json.fallback.cooling[0].retry_in_s > 0);
  });

  it("skips the backend that cools down instead of asking it again", async () => {
    flaky.seen.length = 0;
    steady.seen.length = 0;
    const res = await server.post("/ask", { prompt: "again", model: "flaky", fallback: ["steady"] });
    assert.equal(res.status, 200, res.text);
    assert.equal(res.json.model, "steady");
    assert.equal(flaky.seen.length, 0, "the cooling backend is not called");
    assert.equal(steady.seen.length, 1);
    assert.equal(res.json.fallback_from, undefined);
  });

  it("streams: announces the model and answers from the next one", async () => {
    const res = await server.post("/ask/stream", { prompt: "hi", model: "flaky", fallback: ["steady"] });
    assert.equal(res.status, 200);
    const events = sse(res.text);
    assert.deepEqual(events.map((e) => e.model ?? e.delta), ["steady", "steady"]);
  });

  it("uses the setting fallback_chain for a request without a model, and only then", async () => {
    assert.equal((await server.put("/settings", { fallback_chain: "flaky, steady" })).status, 200);
    steady.seen.length = 0;
    const chained = await server.post("/ask", { prompt: "hi" });
    assert.equal(chained.status, 200, chained.text);
    assert.equal(chained.json.model, "steady");
    const named = await server.post("/ask", { prompt: "hi", model: "flaky" });
    assert.equal(named.status, 502, "a named model does not take the default chain");
    assert.equal((await server.get("/health")).json.fallback.chain.join(), "flaky,steady");
  });

  it("fails with the last error when every model of the chain is down, and validates its inputs", async () => {
    const down = await server.post("/ask", { prompt: "hi", model: "flaky", fallback: ["flaky2-missing-key"] });
    assert.equal(down.status, 502);
    assert.equal((await server.post("/ask", { prompt: "hi", fallback: "steady" })).status, 400);
    assert.equal((await server.post("/ask", { prompt: "hi", fallback: [1] })).status, 400);
    assert.equal((await server.put("/settings", { fallback_chain: "a,b,c,d,e,f,g,h,i" })).status, 400);
    assert.equal((await server.put("/settings", { fallback_cooldown_s: "0" })).status, 400);
    assert.equal((await server.put("/settings", { fallback_cooldown_s: "5" })).status, 200);
    assert.equal((await server.get("/health")).json.fallback.cooldown_s, 5);
  });
});

// A stand-in Ollama with a context of 100 tokens (a word is one). It answers as Ollama 0.30 does: a longer prompt loses
// its beginning without a word, or is refused when the request says "truncate": false (no newline ends that body).
function startOllama() {
  const seen = [];
  const server = http.createServer((req, res) => {
    const chunks = [];
    req.on("data", (c) => chunks.push(c));
    req.on("end", () => {
      const reply = (status, value, end = "") => {
        res.writeHead(status, { "Content-Type": "application/json" });
        res.end(JSON.stringify(value) + end);
      };
      if (req.url === "/api/show") return reply(200, { model_info: { "x.context_length": 100 } });
      if (req.url !== "/api/generate") return reply(200, { models: [] });
      const body = JSON.parse(Buffer.concat(chunks).toString("utf8"));
      seen.push(body);
      const tokens = body.prompt.split(" ").length;
      if (tokens > 100 && body.truncate === false) {
        const message = `request (${tokens} tokens) exceeds the available context size (100 tokens), try increasing it`;
        return reply(400, { error: JSON.stringify({ error: { code: 400, message, type: "exceed_context_size_error" } }) });
      }
      return reply(200, { response: "local", done: true }, "\n");
    });
  });
  return new Promise((resolve) =>
    server.listen(0, "127.0.0.1", () =>
      resolve({ port: server.address().port, seen, close: () => new Promise((r) => server.close(r)) }),
    ),
  );
}

describe("a prompt larger than the context", () => {
  const LONG = "word ".repeat(150).trim();
  let ollama;
  let large;
  let server;

  before(async () => {
    ollama = await startOllama();
    large = await startBackend({ fail: false, tag: "large" });
    server = await startServer({ env: { AI_DESKTOP_OLLAMA_HOST: `http://127.0.0.1:${ollama.port}` } });
    const base_url = `http://127.0.0.1:${large.port}/v1`;
    for (const [id, context_length] of [["large", 8192], ["same", 100], ["silent", null]]) {
      const res = await server.post("/models/custom", { id, provider: "openai-compatible", base_url, context_length });
      assert.equal(res.status, 201, res.text);
    }
  });
  after(async () => {
    await server.stop();
    await ollama.close();
    await large.close();
  });

  const overflow = [{ model: "local", error_kind: "context_overflow" }];

  it("goes on to a model with a larger context only, and starts no cooldown", async () => {
    const body = { prompt: LONG, model: "local", fallback: ["same", "silent", "large"] };
    const res = await server.post("/ask", body);
    assert.equal(res.status, 200, res.text);
    assert.equal(res.json.model, "large");
    assert.deepEqual(res.json.fallback_from, overflow);
    assert.equal(large.seen.length, 1, "neither the one as small nor the one nobody knows was asked");

    const events = sse((await server.post("/ask/stream", body)).text);
    assert.deepEqual(events, [{ model: "local" }, { model: "large", fallback_from: overflow }, { delta: "large" }]);

    assert.deepEqual((await server.get("/health")).json.fallback.cooling, []);
    const short = await server.post("/ask", { ...body, prompt: "hi" });
    assert.equal(short.json.model, "local");
  });

  it("says so when no model of the chain is larger", async () => {
    large.seen.length = 0;
    const body = { prompt: LONG, model: "local", fallback: ["same", "silent"] };
    const said = /exceeds the available context size[^]*no other model of the chain is known to have a larger context/;
    const res = await server.post("/ask", body);
    assert.equal(res.status, 502);
    assert.match(res.json.error.message, said);
    const events = sse((await server.post("/ask/stream", body)).text);
    assert.match(events.at(-1).error.message, said);
    assert.equal(large.seen.length, 0);
    const { events: log } = (await server.get("/usage")).json;
    assert.ok(log.some((e) => e.model === "local" && e.error_kind === "context_overflow"));
  });

  it("leaves a request without a chain as it was", async () => {
    ollama.seen.length = 0;
    const res = await server.post("/ask", { prompt: LONG, model: "local" });
    assert.equal(res.status, 200, res.text);
    assert.equal("truncate" in ollama.seen[0], false);
  });
});
