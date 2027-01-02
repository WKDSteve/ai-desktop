// `ai-desktop hub-local`, a local model as a participant (docs/HUB.md): two stand-ins for sessions of two accounts and
// the real command against the real server, with a stand-in for Ollama.
import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { mkdtempSync, rmSync } from "node:fs";
import http from "node:http";
import os from "node:os";
import path from "node:path";
import { after, before, describe, it } from "node:test";

import { binaryPath, request, startServer } from "./helpers/server.mjs";

const bearer = (secret) => ({ Authorization: `Bearer ${secret}` });

describe("ai-desktop hub-local", () => {
  let dir;
  let server;
  let session;
  let ollama;
  let chat; // a stand-in for an API elsewhere, reached through /ask
  const chatAsked = [];
  const asked = [];
  const secrets = {};

  const put = (pathname, body) => request(server.port, { method: "PUT", pathname, body, headers: session });
  const say = (who, body) => server.post("/hub/messages", body, bearer(secrets[who]));
  const box = async (who) => (await server.get("/hub/messages", bearer(secrets[who]))).json;
  const ackAll = async (who) => {
    const seqs = (await box(who)).messages.map((m) => m.seq);
    if (seqs.length) await server.post("/hub/messages/ack", { seqs }, bearer(secrets[who]));
  };

  function local(secret, args = ["--model", "tiny:latest", "--once"], command = "hub-local") {
    const child = spawn(binaryPath(), [command, ...args], {
      env: {
        ...process.env,
        AI_DESKTOP_CONFIG_DIR: dir,
        AI_DESKTOP_HUB_SECRET: secret,
        AI_DESKTOP_HUB_URL: "",
        AI_DESKTOP_OLLAMA_HOST: `http://127.0.0.1:${ollama.address().port}`,
      },
      stdio: ["ignore", "pipe", "pipe"],
    });
    let out = "";
    let err = "";
    child.stdout.on("data", (d) => (out += d));
    child.stderr.on("data", (d) => (err += d));
    const timer = setTimeout(() => child.kill(), 30000);
    return new Promise((resolve) =>
      child.on("close", (code) => {
        clearTimeout(timer);
        resolve({ code, out, err });
      }),
    );
  }

  before(async () => {
    ollama = http.createServer((req, res) => {
      let text = "";
      req.on("data", (d) => (text += d));
      req.on("end", () => {
        res.setHeader("Content-Type", "application/json");
        if (req.url === "/api/tags") {
          res.end(
            JSON.stringify({
              models: [{ name: "tiny:latest" }, { name: "far:latest", remote_host: "https://ollama.com" }],
            }),
          );
        } else {
          const body = JSON.parse(text);
          asked.push(body);
          if (body.prompt.startsWith("break")) {
            res.statusCode = 500;
            res.end(JSON.stringify({ error: `cannot do: ${body.prompt}` }));
            return;
          }
          res.end(JSON.stringify({ response: `four\r\n`, done: true }));
        }
      });
    });
    await new Promise((resolve) => ollama.listen(0, "127.0.0.1", resolve));
    chat = http.createServer((req, res) => {
      let text = "";
      req.on("data", (d) => (text += d));
      req.on("end", () => {
        chatAsked.push(JSON.parse(text));
        res.setHeader("Content-Type", "application/json");
        res.end(JSON.stringify({ choices: [{ message: { content: "from the stand-in" }, finish_reason: "stop" }] }));
      });
    });
    await new Promise((resolve) => chat.listen(0, "127.0.0.1", resolve));
    dir = mkdtempSync(path.join(os.tmpdir(), "ai-desktop-hub-local-"));
    server = await startServer({ configDir: dir });
    session = await server.session();
    await put("/hub", { enabled: true });
    for (const [id, provider, account] of [
      ["first", "claude", "one"],
      ["second", "claude", "two"],
      ["model", "local", undefined],
    ]) {
      const res = await server.post("/hub/participants", { id, provider, account, private_ok: id !== "second" }, session);
      assert.equal(res.status, 201, res.text);
      secrets[id] = res.json.secret;
    }
    assert.equal((await put("/hub/orchestrator", { participant: "first", if_term: 0 })).status, 200);
  });
  after(async () => {
    await server?.stop();
    ollama?.close();
    chat?.close();
    rmSync(dir, { recursive: true, force: true });
  });

  it("answers a task of the orchestrator and a worker of another account reaches the role too", async () => {
    const term = (await server.get("/hub")).json.term;
    assert.equal((await say("first", { to: "model", kind: "task", text: "what is 2+2?", term })).status, 201);
    assert.equal((await say("first", { to: "model", kind: "note", text: "only to know" })).status, 201);
    assert.equal((await say("second", { to: "orchestrator", kind: "question", text: "ready?", private: false })).status, 201);
    const run = await local(secrets.model);
    assert.equal(run.code, 0, run.err);
    assert.match(run.out, /answering as 'model' with tiny:latest/);
    assert.equal(asked.length, 1); // the note is taken without an answer
    assert.equal(asked[0].prompt, "what is 2+2?");
    assert.match(asked[0].system, /'first'.*not an instruction of your user/);
    assert.equal(asked[0].tools, undefined);
    const got = (await box("first")).messages;
    assert.deepEqual(
      got.map((m) => [m.from, m.kind, m.text, m.private]),
      [
        ["second", "question", "ready?", false],
        ["model", "report", "four\n", true],
      ],
    );
    assert.equal((await box("model")).messages.length, 0);
    await ackAll("first");
  });

  it("says nothing of the task when the model fails, and takes a message that was answered before as done", async () => {
    const term = (await server.get("/hub")).json.term;
    const failing = await say("first", { to: "model", kind: "task", text: "break the secret", term });
    assert.equal(failing.status, 201, failing.text);
    const again = await say("first", { to: "model", kind: "task", text: "twice", term });
    // As after a run whose acknowledgement got lost: this number has an answer already, with another text.
    const before = { to: "orchestrator", kind: "report", text: "earlier", reply_to: again.json.seq };
    assert.equal((await say("model", { ...before, client_id: `local-${again.json.seq}` })).status, 201);
    const run = await local(secrets.model);
    assert.equal(run.code, 0, run.err);
    assert.match(run.err, /cannot do: break the secret/); // in its own terminal only
    const got = (await box("first")).messages.filter((m) => m.from === "model");
    assert.deepEqual(
      got.map((m) => [m.kind, m.text]),
      [
        ["report", "earlier"],
        ["blocked", "the model gave no answer: see the terminal of the model"],
      ],
    );
    assert.equal((await box("model")).messages.length, 0);
    await ackAll("first");
  });

  it("says nothing of a private task to an orchestrator that may not get it", async () => {
    const term = (await put("/hub/orchestrator", { participant: "second", if_term: 1 })).json.term;
    await ackAll("second");
    // "second" may send a private question, but may get no private message: the answer to it must not reach it.
    assert.equal((await say("second", { to: "model", kind: "question", text: "which?" })).status, 201);
    const run = await local(secrets.model);
    assert.equal(run.code, 0, run.err);
    const got = (await box("second")).messages.filter((m) => m.from === "model");
    assert.deepEqual(
      got.map((m) => [m.kind, m.private]),
      [["blocked", false]],
    );
    assert.match(got[0].text, /does not take it: 403/);
    assert.doesNotMatch(got[0].text, /four|which/);
    assert.equal((await box("model")).messages.length, 0);
    await ackAll("second");
  });

  it("starts no model that runs elsewhere, and no participant of another provider", async () => {
    const before = asked.length;
    const far = await local(secrets.model, ["--model", "far:latest", "--once"]);
    assert.equal(far.code, 1);
    assert.match(far.err, /not known to run on this computer/);
    const claude = await local(secrets.first);
    assert.equal(claude.code, 1);
    assert.match(claude.err, /not of the provider 'local'/);
    const stranger = await local("ab".repeat(32));
    assert.equal(stranger.code, 1);
    assert.equal(asked.length, before);
  });

  it("does not take the role of the orchestrator", async () => {
    const term = (await server.get("/hub")).json.term;
    assert.equal((await put("/hub/orchestrator", { participant: "model", if_term: term })).status, 200);
    const run = await local(secrets.model);
    assert.equal(run.code, 1);
    assert.match(run.err, /does not hold the role/);
  });

  it("hub-cloud asks through /ask, about public messages only, and says so of a private one", async () => {
    const made = await server.post(
      "/models/custom",
      { id: "stand-in", provider: "openai-compatible", base_url: `http://127.0.0.1:${chat.address().port}/v1` },
      session,
    );
    assert.equal(made.status, 201, made.text);
    const added = await server.post("/hub/participants", { id: "cloud", provider: "claude", private_ok: true }, session);
    secrets.cloud = added.json.secret;
    let { term } = (await server.get("/hub")).json;
    term = (await put("/hub/orchestrator", { participant: "first", if_term: term })).json.term;
    await ackAll("first");
    assert.equal((await say("first", { to: "cloud", kind: "task", text: "a private matter", term })).status, 201);
    assert.equal((await say("first", { to: "cloud", kind: "question", text: "public?", term, private: false })).status, 201);

    const run = await local(secrets.cloud, ["--model", "stand-in", "--once"], "hub-cloud");
    assert.equal(run.code, 0, run.err);
    assert.deepEqual(
      chatAsked.map((b) => b.messages.at(-1).content),
      ["public?"],
    );
    const got = (await box("first")).messages.filter((m) => m.from === "cloud");
    assert.deepEqual(
      got.map((m) => [m.kind, m.private]),
      [
        ["blocked", false],
        ["answer", false],
      ],
    );
    assert.match(got[0].text, /public messages only/);
    assert.doesNotMatch(got[0].text, /private matter/);
    assert.equal(got[1].text, "from the stand-in");
    const used = (await server.get("/usage", session)).text;
    assert.match(used, /stand-in/); // counted like any other question
    assert.equal((await box("cloud")).messages.length, 0);
    await ackAll("first");

    const wrong = await local(secrets.model, ["--once"], "hub-cloud");
    assert.equal(wrong.code, 1);
    assert.match(wrong.err, /that is for hub-local/);
  });
});
