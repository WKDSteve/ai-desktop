// A job of the kind image (docs/JOBS.md "Images"): a short prompt becomes a badge, kept as a file until the caller
// accepts it (it gets the bytes) or rejects it (the file goes). The default draws an SVG with a local model (a mock
// that speaks the OpenAI protocol on 127.0.0.1); OpenAI's Images API only with the setting image_backend = openai,
// and then a stand-in on 127.0.0.1 answers (AI_DESKTOP_OPENAI_BASE_URL): no real call, no cost.
import assert from "node:assert/strict";
import { existsSync, mkdirSync, mkdtempSync, readdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import http from "node:http";
import os from "node:os";
import path from "node:path";
import { after, before, describe, it } from "node:test";

import { NO_AUTH, startServer } from "./helpers/server.mjs";

const GOOD_SVG =
  '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 256 256" width="256" height="256">' +
  '<circle cx="128" cy="128" r="120" fill="#c00"/><path d="M128 40 L150 110 L220 110 Z" fill="#fd0"/></svg>';
// A 1x1 PNG.
const PNG_B64 = "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==";

// A local model that speaks the OpenAI protocol: streams what `reply()` gives, records every request.
function startChatMock(reply) {
  const seen = [];
  const server = http.createServer((req, res) => {
    const chunks = [];
    req.on("data", (c) => chunks.push(c));
    req.on("end", () => {
      seen.push({ url: req.url, body: JSON.parse(Buffer.concat(chunks).toString("utf8") || "{}") });
      res.writeHead(200, { "Content-Type": "text/event-stream" });
      res.write(`data: ${JSON.stringify({ choices: [{ delta: { content: reply() } }] })}\n\n`);
      res.end("data: [DONE]\n\n");
    });
  });
  return new Promise((resolve) =>
    server.listen(0, "127.0.0.1", () => resolve({ port: server.address().port, seen, close: () => new Promise((r) => server.close(r)) })),
  );
}

// The stand-in of OpenAI's Images API: answers what `reply()` gives, records every request with its headers.
function startImagesMock(reply) {
  const seen = [];
  const server = http.createServer((req, res) => {
    const chunks = [];
    req.on("data", (c) => chunks.push(c));
    req.on("end", () => {
      seen.push({ url: req.url, authorization: req.headers.authorization, body: JSON.parse(Buffer.concat(chunks).toString("utf8") || "{}") });
      const { status = 200, body, raw } = reply();
      res.writeHead(status, { "Content-Type": "application/json" });
      res.end(raw ?? JSON.stringify(body));
    });
  });
  return new Promise((resolve) =>
    server.listen(0, "127.0.0.1", () => resolve({ port: server.address().port, seen, close: () => new Promise((r) => server.close(r)) })),
  );
}

function body(extra = {}) {
  return {
    source: "tasks-desktop",
    task_id: "tasks.nvim/lernpfad-reiten",
    title: "Badge: Reiten",
    markdown: "ein roter Stern auf einem Pferd",
    vault: "E:/repos/tasks-vault",
    area: "tasks.nvim",
    mode: "run",
    kind: "image",
    ...extra,
  };
}

async function until(server, id) {
  const deadline = Date.now() + 15000;
  for (;;) {
    const job = (await server.get(`/jobs/${id}`)).json;
    if (job.status !== "running" || Date.now() > deadline) return job;
    await new Promise((r) => setTimeout(r, 100));
  }
}

const pictures = (server) => {
  const dir = path.join(server.configDir, "images");
  return existsSync(dir) ? readdirSync(dir) : [];
};

describe("an image job with the default backend (an SVG of a local model)", () => {
  let root;
  let server;
  let chat;
  let images;
  let answer = "";

  before(async () => {
    root = mkdtempSync(path.join(os.tmpdir(), "ai-desktop-image-"));
    chat = await startChatMock(() => answer);
    images = await startImagesMock(() => ({ body: { data: [{ b64_json: PNG_B64 }] } }));
    const configDir = path.join(root, "config");
    mkdirSync(configDir);
    writeFileSync(
      path.join(configDir, "config.json"),
      JSON.stringify({
        version: 1,
        settings: {},
        custom_models: [{ id: "mock-local", provider: "openai-compatible", base_url: `http://127.0.0.1:${chat.port}/v1` }],
      }),
    );
    // A key and an address of OpenAI are there: the default backend must still send nothing to them.
    server = await startServer({
      configDir,
      env: {
        AI_DESKTOP_JOBS_PER_MINUTE: "1000",
        AI_DESKTOP_DEFAULT_MODEL: "mock-local",
        OPENAI_API_KEY: "test-key-not-real",
        AI_DESKTOP_OPENAI_BASE_URL: `http://127.0.0.1:${images.port}`,
      },
    });
  });
  after(async () => {
    await server?.stop();
    await chat?.close();
    await images?.close();
    rmSync(root, { recursive: true, force: true });
  });

  it("refuses a bad size or style, an empty prompt and image options on another kind", async () => {
    assert.equal((await server.post("/jobs", body({ image: { size: 300 } }))).status, 400);
    assert.equal((await server.post("/jobs", body({ image: { style: "photo" } }))).status, 400);
    assert.equal((await server.post("/jobs", body({ markdown: "  " }))).status, 400);
    assert.equal((await server.post("/jobs", body({ kind: "handoff", image: { size: 64 } }))).status, 400);
  });

  it("draws an SVG with the local model, keeps it as a file and serves it for an <img> only", async () => {
    answer = "Hier ist das Badge:\n```svg\n" + GOOD_SVG + "\n```";
    const res = await server.post("/jobs", body({ image: { size: 256, style: "badge" } }));
    assert.equal(res.status, 201, res.text);
    assert.equal(res.json.status, "running");
    const job = await until(server, res.json.job_id);
    assert.equal(job.status, "done", JSON.stringify(job));
    assert.equal(job.model, "mock-local");
    assert.match(job.note, /image: SVG of mock-local/);
    assert.equal(job.image.schema, "ai-desktop-image/1");
    assert.equal(job.image.state, "ready");
    assert.equal(job.image.format, "svg");
    assert.equal(job.image.media_type, "image/svg+xml");
    assert.equal(job.image.backend, "svg");
    assert.equal(job.image.size, 256);
    assert.equal(job.image.style, "badge");
    assert.equal(job.image.bytes, Buffer.byteLength(GOOD_SVG));
    assert.equal(readFileSync(job.image.file, "utf8"), GOOD_SVG);
    assert.deepEqual(job.image_options, { size: 256, style: "badge" });

    const asked = chat.seen.at(-1).body.messages.map((m) => m.content).join("\n");
    assert.match(asked, /```text\nein roter Stern auf einem Pferd\n```/);
    assert.match(asked, /viewBox="0 0 256 256"/);
    assert.equal(images.seen.length, 0, "nothing went to OpenAI");

    const pic = await server.get(`/jobs/${job.id}/image`);
    assert.equal(pic.status, 200);
    assert.equal(pic.text, GOOD_SVG);
    assert.match(pic.headers["content-type"], /^image\/svg\+xml/);
    assert.equal(pic.headers["content-security-policy"], "default-src 'none'; style-src 'unsafe-inline'; sandbox");
    assert.equal(pic.headers["x-content-type-options"], "nosniff");
    assert.equal(pic.headers["cache-control"], "no-store");
    assert.equal((await server.get(`/jobs/${job.id}/image`, NO_AUTH)).status, 401);
    assert.equal((await server.post(`/jobs/${job.id}/image/reject`, {}, NO_AUTH)).status, 401);
  });

  it("rejecting removes the file, and nothing is left to accept", async () => {
    answer = GOOD_SVG;
    const job = await until(server, (await server.post("/jobs", body())).json.job_id);
    assert.equal(job.image.state, "ready");
    const file = job.image.file;
    assert.ok(existsSync(file));
    const no = await server.post(`/jobs/${job.id}/image/reject`, {});
    assert.equal(no.status, 200, no.text);
    assert.equal(no.json.image.state, "rejected");
    assert.equal(no.json.data, undefined);
    assert.equal(no.json.image.file, undefined);
    assert.ok(!existsSync(file), "the rejected picture is gone");
    assert.equal((await server.post(`/jobs/${job.id}/image/accept`, {})).status, 409);
    assert.equal((await server.get(`/jobs/${job.id}/image`)).status, 404);
    assert.equal((await server.get(`/jobs/${job.id}`)).json.image.state, "rejected");
  });

  it("accepting hands over the bytes and removes the file: ai-desktop keeps nothing", async () => {
    answer = GOOD_SVG;
    const job = await until(server, (await server.post("/jobs", body())).json.job_id);
    const file = job.image.file;
    const yes = await server.post(`/jobs/${job.id}/image/accept`, {});
    assert.equal(yes.status, 200, yes.text);
    assert.equal(yes.json.image.state, "accepted");
    assert.equal(Buffer.from(yes.json.data, "base64").toString("utf8"), GOOD_SVG);
    assert.ok(!existsSync(file));
    assert.equal((await server.post(`/jobs/${job.id}/image/reject`, {})).status, 409);
  });

  it("putting the job away removes its picture", async () => {
    answer = GOOD_SVG;
    const job = await until(server, (await server.post("/jobs", body())).json.job_id);
    assert.ok(existsSync(job.image.file));
    assert.equal((await server.del(`/jobs/${job.id}`)).status, 204);
    assert.ok(!existsSync(job.image.file));
  });

  it("the picture routes want a proof and the own host, and know which job and which file", async () => {
    answer = GOOD_SVG;
    const job = await until(server, (await server.post("/jobs", body())).json.job_id);
    assert.equal(job.image.state, "ready");
    assert.equal((await server.post(`/jobs/${job.id}/image/accept`, {}, NO_AUTH)).status, 401);
    const rebind = { Host: `rebind.example:${server.port}` };
    assert.equal((await server.get(`/jobs/${job.id}/image`, rebind)).status, 403);
    assert.equal((await server.post(`/jobs/${job.id}/image/accept`, {}, rebind)).status, 403);
    assert.equal((await server.post(`/jobs/${job.id}/image/reject`, {}, rebind)).status, 403);
    assert.ok(existsSync(job.image.file), "a refused answer leaves the picture");
    for (const route of ["accept", "reject"]) {
      assert.equal((await server.post(`/jobs/no-such-job/image/${route}`, {})).status, 404);
    }
    assert.equal((await server.get("/jobs/no-such-job/image")).status, 404);
    // The file went away under ai-desktop: accepting says so and hands over nothing.
    rmSync(job.image.file);
    const gone = await server.post(`/jobs/${job.id}/image/accept`, {});
    assert.equal(gone.status, 409, gone.text);
    assert.equal(gone.json?.data, undefined);
    assert.equal((await server.post(`/jobs/${job.id}/image/reject`, {})).status, 200);
  });

  it("a file that is no longer a picture is neither served nor handed over", async () => {
    answer = GOOD_SVG;
    const job = await until(server, (await server.post("/jobs", body())).json.job_id);
    assert.equal((await server.get(`/jobs/${job.id}/image`)).status, 200);
    writeFileSync(job.image.file, GOOD_SVG.replace("</svg>", "<script>alert(1)</script></svg>"));
    assert.equal((await server.get(`/jobs/${job.id}/image`)).status, 404);
    const yes = await server.post(`/jobs/${job.id}/image/accept`, {});
    assert.equal(yes.status, 409, yes.text);
    assert.equal(yes.json?.data, undefined);
    assert.equal((await server.post(`/jobs/${job.id}/image/reject`, {})).status, 200);
  });

  it("the policy of the dashboard lets a picture come from a blob: and nothing else from one", async () => {
    const policy = (await server.get("/")).headers["content-security-policy"];
    assert.match(policy, /img-src 'self' data: blob:;/);
    assert.equal(policy.split("blob:").length, 2);
  });

  it("a new run of the job removes the picture of the run before", async () => {
    answer = GOOD_SVG;
    const job = await until(server, (await server.post("/jobs", body())).json.job_id);
    const first = job.image.file;
    assert.ok(existsSync(first));
    const again = await server.post(`/jobs/${job.id}/run`, {});
    assert.equal(again.status, 200, again.text);
    const next = await until(server, job.id);
    assert.equal(next.status, "done", JSON.stringify(next));
    assert.ok(!existsSync(first), "the picture of the first run is gone");
    assert.notEqual(next.image.file, first);
    assert.ok(existsSync(next.image.file));
    assert.equal((await server.post(`/jobs/${job.id}/image/reject`, {})).status, 200);
  });

  it("refuses a prompt longer than 2000 bytes", async () => {
    assert.equal((await server.post("/jobs", body({ markdown: "ä".repeat(1001) }))).status, 400);
    assert.equal((await server.post("/jobs", body({ markdown: "a".repeat(2000) }))).status, 201);
  });

  it("an SVG with a script or an outside reference is not kept", async () => {
    const before = pictures(server).length;
    for (const svg of [
      GOOD_SVG.replace("</svg>", "<script>alert(1)</script></svg>"),
      GOOD_SVG.replace('fill="#c00"', 'fill="#c00" onload="alert(1)"'),
      GOOD_SVG.replace('fill="#c00"', 'fill="url(https://example.com/x)"'),
      "I cannot draw that.",
    ]) {
      answer = svg;
      const job = await until(server, (await server.post("/jobs", body())).json.job_id);
      assert.equal(job.status, "done", JSON.stringify(job));
      assert.equal(job.image, undefined);
      assert.ok(job.image_error, "says why");
    }
    assert.equal(pictures(server).length, before, "no file was written");
  });

  it("sends the prompt to no outside service: a cloud model and gpt-image are refused before anything is sent", async () => {
    const asked = chat.seen.length;
    for (const model of ["gpt-image-1", "gpt-4o", "claude-code"]) {
      const res = await server.post("/jobs", body({ model }));
      assert.equal(res.status, 201, res.text);
      const job = await until(server, res.json.job_id);
      assert.equal(job.status, "failed", JSON.stringify(job));
      assert.match(job.error, /nothing was sent/);
    }
    assert.equal(images.seen.length, 0);
    assert.equal(chat.seen.length, asked);
  });

  it("the setting image_backend takes svg or openai only", async () => {
    assert.equal((await server.put("/settings", { image_backend: "midjourney" })).status, 400);
    const settings = (await server.get("/settings")).json.settings;
    assert.equal(settings.image_backend.value ?? settings.image_backend, "svg");
  });
});

describe("an image job with image_backend = openai (a stand-in of the Images API)", () => {
  let server;
  let images;
  let reply = () => ({ body: { data: [{ b64_json: PNG_B64 }], usage: { input_tokens: 12, output_tokens: 34 } } });

  before(async () => {
    images = await startImagesMock(() => reply());
    server = await startServer({
      env: {
        AI_DESKTOP_JOBS_PER_MINUTE: "1000",
        AI_DESKTOP_IMAGE_BACKEND: "openai",
        AI_DESKTOP_PRIVATE_AREAS: "kunde",
        OPENAI_API_KEY: "test-key-not-real",
        AI_DESKTOP_OPENAI_BASE_URL: `http://127.0.0.1:${images.port}`,
      },
    });
  });
  after(async () => {
    await server?.stop();
    await images?.close();
  });

  it("asks gpt-image for a cheap square PNG and keeps it until the answer", async () => {
    const res = await server.post("/jobs", body({ image: { size: 128 } }));
    assert.equal(res.status, 201, res.text);
    const job = await until(server, res.json.job_id);
    assert.equal(job.status, "done", JSON.stringify(job));
    assert.equal(job.model, "gpt-image-1");
    assert.equal(job.image.format, "png");
    assert.equal(job.image.media_type, "image/png");
    assert.equal(job.image.backend, "openai");
    assert.equal(job.image.size, 128);
    assert.equal(job.image.width, 1024);
    assert.deepEqual(readFileSync(job.image.file), Buffer.from(PNG_B64, "base64"));

    const call = images.seen.at(-1);
    assert.equal(call.url, "/v1/images/generations");
    assert.equal(call.authorization, "Bearer test-key-not-real");
    assert.equal(call.body.model, "gpt-image-1");
    assert.equal(call.body.quality, "low");
    assert.equal(call.body.size, "1024x1024");
    assert.equal(call.body.n, 1);
    assert.match(call.body.prompt, /ein roter Stern auf einem Pferd/);

    const usage = (await server.get("/usage")).json;
    assert.ok(JSON.stringify(usage).includes("gpt-image-1"), "the call is in the usage log");

    const yes = await server.post(`/jobs/${job.id}/image/accept`, {});
    assert.equal(yes.status, 200);
    assert.equal(yes.json.data, PNG_B64);
    assert.ok(!existsSync(job.image.file));
  });

  it("a private area waits for a yes before the prompt goes to OpenAI", async () => {
    const calls = images.seen.length;
    const res = await server.post("/jobs", body({ area: "kunde", task_id: "kunde/x" }));
    assert.equal(res.status, 201, res.text);
    assert.equal(res.json.status, "needs_confirmation");
    assert.equal(images.seen.length, calls);
    const yes = await server.post(`/jobs/${res.json.job_id}/run`, { confirm_private: true });
    assert.equal(yes.status, 200, yes.text);
    const job = await until(server, res.json.job_id);
    assert.equal(job.status, "done", JSON.stringify(job));
    assert.equal(images.seen.length, calls + 1);
  });

  it("a usage of another type counts as 0 and never loses a good picture", async () => {
    reply = () => ({ body: { data: [{ b64_json: PNG_B64 }], usage: { input_tokens: null, output_tokens: "34" } } });
    const job = await until(server, (await server.post("/jobs", body())).json.job_id);
    assert.equal(job.status, "done", JSON.stringify(job));
    assert.equal(job.image.format, "png");
    assert.equal((await server.post(`/jobs/${job.id}/image/reject`, {})).status, 200);
  });

  it("an answer far beyond the limit is cut off while it is read and still reaches the usage log", async () => {
    const logFile = path.join(server.configDir, "usage.jsonl");
    const failed = () =>
      (existsSync(logFile) ? readFileSync(logFile, "utf8") : "")
        .split("\n")
        .filter((line) => line.includes('"gpt-image-1"') && line.includes('"ok":false')).length;
    const before = failed();
    // Not JSON on purpose: a client that buffers the whole answer first would fail with "invalid JSON response",
    // only one that stops reading at the limit says "larger than the limit".
    reply = () => ({ raw: "x".repeat(40 * 1024 * 1024) });
    const job = await until(server, (await server.post("/jobs", body())).json.job_id);
    assert.equal(job.status, "failed", JSON.stringify(job));
    assert.match(job.error, /larger than the limit/);
    assert.equal(failed(), before + 1, "the paid, aborted call is in the usage log");
  });

  it("an error or an answer that is no PNG fails the job and keeps no file", async () => {
    const before = pictures(server).length;
    reply = () => ({ status: 400, body: { error: { message: "billing hard limit reached" } } });
    let job = await until(server, (await server.post("/jobs", body())).json.job_id);
    assert.equal(job.status, "failed");
    assert.match(job.error, /billing hard limit reached/);
    reply = () => ({ body: { data: [{ b64_json: Buffer.from("GIF89a").toString("base64") }] } });
    job = await until(server, (await server.post("/jobs", body())).json.job_id);
    assert.equal(job.status, "failed");
    assert.match(job.error, /not a PNG/);
    reply = () => ({ body: { data: [{ b64_json: "not base64 !" }] } });
    job = await until(server, (await server.post("/jobs", body())).json.job_id);
    assert.equal(job.status, "failed");
    assert.match(job.error, /not base64/);
    reply = () => ({ body: { data: [{ b64_json: "A".repeat(12 * 1024 * 1024) }] } });
    job = await until(server, (await server.post("/jobs", body())).json.job_id);
    assert.equal(job.status, "failed");
    assert.match(job.error, /larger than the limit/);
    reply = () => ({ body: { data: [] } });
    job = await until(server, (await server.post("/jobs", body())).json.job_id);
    assert.equal(job.status, "failed");
    assert.match(job.error, /holds no picture/);
    assert.equal(pictures(server).length, before);
  });
});

// The question of a private area must not depend on how models::resolve sees the name: gpt-image goes to OpenAI
// (run_image) also when a prefix override leaves it out or a custom model takes its id.
for (const [what, env, customModels] of [
  ["AI_DESKTOP_PREFIXES_OPENAI leaves gpt-image out", { AI_DESKTOP_PREFIXES_OPENAI: "gpt-4,o1-" }, []],
  ["a custom model of provider ollama is called gpt-image-1", {}, [{ id: "gpt-image-1", provider: "ollama" }]],
]) {
  describe(`a private image job for OpenAI waits for a yes when ${what}`, () => {
    let root;
    let server;
    let images;

    before(async () => {
      root = mkdtempSync(path.join(os.tmpdir(), "ai-desktop-image-private-"));
      images = await startImagesMock(() => ({ body: { data: [{ b64_json: PNG_B64 }] } }));
      const configDir = path.join(root, "config");
      mkdirSync(configDir);
      writeFileSync(
        path.join(configDir, "config.json"),
        JSON.stringify({ version: 1, settings: {}, custom_models: customModels }),
      );
      server = await startServer({
        configDir,
        env: {
          AI_DESKTOP_JOBS_PER_MINUTE: "1000",
          AI_DESKTOP_IMAGE_BACKEND: "openai",
          AI_DESKTOP_PRIVATE_AREAS: "kunde",
          OPENAI_API_KEY: "test-key-not-real",
          AI_DESKTOP_OPENAI_BASE_URL: `http://127.0.0.1:${images.port}`,
          ...env,
        },
      });
    });
    after(async () => {
      await server?.stop();
      await images?.close();
      rmSync(root, { recursive: true, force: true });
    });

    it("holds the job and sends nothing", async () => {
      for (const model of [undefined, "gpt-image-1", "gpt-image-1-mini"]) {
        const res = await server.post("/jobs", body({ area: "kunde", task_id: "kunde/x", ...(model ? { model } : {}) }));
        assert.equal(res.status, 201, res.text);
        assert.equal(res.json.status, "needs_confirmation", `${model}: ${res.text}`);
        const held = await server.post(`/jobs/${res.json.job_id}/run`, {});
        assert.equal(held.status, 409, held.text);
      }
      await new Promise((r) => setTimeout(r, 300));
      assert.equal(images.seen.length, 0, "nothing went to OpenAI");
    });
  });
}

// The general rule about models speaks about what draws a picture too: an excluded model gets nothing, and it is not
// replaced. The second case is a name models::resolve would take elsewhere; run_image sends it to OpenAI all the same.
for (const [what, env] of [
  ["by its name", {}],
  ["although a prefix override leaves gpt-image out", { AI_DESKTOP_PREFIXES_OPENAI: "gpt-4,o1-" }],
]) {
  describe(`the rule about models holds a picture of OpenAI ${what}`, () => {
    let root;
    let server;
    let images;

    before(async () => {
      root = mkdtempSync(path.join(os.tmpdir(), "ai-desktop-image-rule-"));
      images = await startImagesMock(() => ({ body: { data: [{ b64_json: PNG_B64 }] } }));
      const configDir = path.join(root, "config");
      mkdirSync(configDir);
      writeFileSync(path.join(configDir, "model-rule.json"), JSON.stringify({ schema: 1, text: "kein GPT", set_by: "test" }));
      server = await startServer({
        configDir,
        env: {
          AI_DESKTOP_JOBS_PER_MINUTE: "1000",
          AI_DESKTOP_IMAGE_BACKEND: "openai",
          OPENAI_API_KEY: "test-key-not-real",
          AI_DESKTOP_OPENAI_BASE_URL: `http://127.0.0.1:${images.port}`,
          ...env,
        },
      });
    });
    after(async () => {
      await server?.stop();
      await images?.close();
      rmSync(root, { recursive: true, force: true });
    });

    it("sends nothing until the person says yes to it", async () => {
      const res = await server.post("/jobs", body());
      assert.equal(res.status, 201, res.text);
      assert.deepEqual([res.json.rule?.why, res.json.rule?.family], ["off", "gpt"], res.text);
      const refused = await server.post(`/jobs/${res.json.job_id}/run`, {});
      assert.equal(refused.status, 409, refused.text);
      assert.match(refused.text, /kein GPT/);
      await new Promise((r) => setTimeout(r, 300));
      assert.equal(images.seen.length, 0, "nothing went to OpenAI");

      const yes = await server.post(`/jobs/${res.json.job_id}/run`, { confirm_rule: true });
      assert.equal(yes.status, 200, yes.text);
      const job = await until(server, res.json.job_id);
      assert.equal(job.status, "done", JSON.stringify(job));
      assert.equal(images.seen.length, 1);
    });
  });
}
