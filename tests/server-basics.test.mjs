// T0: port, dashboard directory, origin check, payload limit, argument errors.
import assert from "node:assert/strict";
import { after, before, describe, it } from "node:test";

import http from "node:http";
import { copyFileSync, mkdirSync, mkdtempSync, readdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import os from "node:os";
import path from "node:path";

import { binaryPath, freePort, repoRoot, runToExit, startServer } from "./helpers/server.mjs";

describe("server basics", () => {
  let server;
  before(async () => {
    server = await startServer();
  });
  after(async () => {
    await server.stop();
  });

  it("answers /health on the configured port", async () => {
    const res = await server.get("/health");
    assert.equal(res.status, 200);
    assert.equal(res.json.status, "ready");
  });

  it("serves the dashboard from AI_DESKTOP_DASHBOARD_DIR although the cwd is elsewhere", async () => {
    const res = await server.get("/");
    assert.equal(res.status, 200);
    assert.match(res.text, /<html/i);
  });

  it("without AI_DESKTOP_DASHBOARD_DIR serves the dashboard next to the program, whatever the cwd", async () => {
    // A copy of the program in a folder of its own, with a dashboard that only this test wrote: what the server
    // serves must come from there, not from the working directory (the helper starts it in the temp folder).
    const dir = mkdtempSync(path.join(os.tmpdir(), "ai-desktop-exe-"));
    const own = await (async () => {
      const exe = path.join(dir, path.basename(binaryPath()));
      copyFileSync(binaryPath(), exe);
      mkdirSync(path.join(dir, "dashboard"));
      writeFileSync(path.join(dir, "dashboard", "index.html"), "<html><body>next-to-the-exe</body></html>");
      return startServer({ bin: exe, env: { AI_DESKTOP_DASHBOARD_DIR: "", LOOMAI_DASHBOARD_DIR: "" } });
    })();
    try {
      const res = await own.get("/");
      assert.equal(res.status, 200);
      assert.match(res.text, /next-to-the-exe/);
    } finally {
      await own.stop();
      rmSync(dir, { recursive: true, force: true });
    }
  });

  it("gives the header icon the favicon, the one copy the icon generator rewrites", async () => {
    const res = await server.get("/");
    assert.match(res.text, /<link rel="icon" href="data:image\/svg\+xml,/);
    assert.equal((await server.get("/app.js")).status, 200);
    // the header shows that same copy (ui/src/main.ts), so the generator of the icons rewrites one place
    assert.match(readFileSync(path.join(repoRoot, "ui/src/main.ts"), "utf8"), /icon: \(document\.querySelector\('link\[rel="icon"\]'\)/);
  });

  it("sends the dashboard's Content-Security-Policy on the page, its script and the API", async () => {
    for (const route of ["/", "/app.js", "/health"]) {
      const res = await server.get(route);
      const csp = res.headers["content-security-policy"] || "";
      assert.match(csp, /default-src 'none'/, route);
      assert.match(csp, /script-src 'self'(;|$)/, `${route}: no inline script`);
      assert.match(csp, /style-src 'self'(;|$)/, `${route}: no inline style`);
      assert.match(csp, /require-trusted-types-for 'script'/, route);
      // one policy: the templates of Svelte, fixed at build time
      assert.match(csp, /trusted-types svelte-trusted-html(;|$)/, route);
      assert.match(csp, /frame-ancestors 'none'/, route);
      assert.equal(res.headers["x-content-type-options"], "nosniff", route);
    }
  });

  it("keeps the page free of what the policy refuses: inline script, handlers, style attributes", async () => {
    const res = await server.get("/");
    assert.doesNotMatch(res.text, /<script>/, "no inline script");
    assert.doesNotMatch(res.text, /\son[a-z]+="/, "no inline handler");
    assert.doesNotMatch(res.text, /\sstyle="/, "no style attribute");
  });

  it("has no way in the sources of the dashboard to turn a string into HTML", () => {
    // Svelte's policy passes what it is given, so the sources must give it nothing but their own markup.
    const src = path.join(repoRoot, "ui/src");
    const files = readdirSync(src, { recursive: true }).filter((name) => /\.(ts|svelte)$/.test(name));
    assert.ok(files.length > 20, `${files.length} files`);
    for (const name of files) {
      const text = readFileSync(path.join(src, name), "utf8");
      assert.doesNotMatch(text, /\{@html|innerHTML|outerHTML|insertAdjacentHTML|createContextualFragment|document\.write|srcdoc/, name);
    }
  });

  it("allows an Origin that matches its own port", async () => {
    for (const host of ["127.0.0.1", "localhost"]) {
      const res = await server.get("/health", { Origin: `http://${host}:${server.port}` });
      assert.equal(res.status, 200, host);
    }
  });

  it("rejects a foreign Origin, including the old hardcoded port 8080", async () => {
    for (const origin of ["http://evil.example", "http://127.0.0.1:8080", "http://localhost:8080"]) {
      const res = await server.get("/health", { Origin: origin });
      assert.equal(res.status, 403, origin);
      assert.match(res.json.error.message, /cross-origin/);
    }
  });

  it("rejects a foreign Host on every route (DNS rebinding), its own names pass", async () => {
    for (const pathname of ["/", "/health", "/settings", "/usage", "/keys", "/models/custom", "/jobs"]) {
      const res = await server.get(pathname, { Host: `rebind.example:${server.port}` });
      assert.equal(res.status, 403, pathname);
      assert.match(res.json.error.message, /unknown host/);
    }
    for (const host of ["127.0.0.1", "localhost", "[::1]"]) {
      const res = await server.get("/settings", { Host: `${host}:${server.port}` });
      assert.equal(res.status, 200, host);
    }
    const otherPort = await server.get("/settings", { Host: `127.0.0.1:${server.port + 1}` });
    assert.equal(otherPort.status, 403);
  });

  it("rejects a request body larger than 1 MiB", async () => {
    const res = await server.post("/ask", { prompt: "x".repeat(1024 * 1024 + 10) });
    assert.equal(res.status, 413);
  });

  it("keeps the ai.nvim contract: /health shape and /ask validation", async () => {
    const health = await server.get("/health");
    assert.equal(health.json.model_router_ready, true);
    assert.deepEqual(Object.keys(health.json.backends).sort(), ["anthropic", "gemini", "ollama", "openai"]);
    const bad = await server.post("/ask", {});
    assert.equal(bad.status, 400);
    assert.match(bad.json.error.message, /prompt/);
  });

  // The handlers read the optional fields with body.value(), which throws on a wrong type: a valid prompt with
  // `model: 1` used to answer 500 from the catch-all.
  it("answers 400, not 500, when an optional /ask field has the wrong type", async () => {
    const cases = [
      [{ prompt: "hi", model: 1 }, /model/],
      [{ prompt: "hi", model: null }, /model/],
      [{ prompt: "hi", system: ["x"] }, /system/],
      [{ prompt: "hi", timeout_ms: "5000" }, /timeout_ms/],
    ];
    for (const [body, pattern] of cases) {
      for (const path of ["/ask", "/ask/stream"]) {
        const res = await server.post(path, body);
        assert.equal(res.status, 400, `${path} ${JSON.stringify(body)}`);
        assert.match(res.json.error.message, pattern);
      }
    }
  });
});

describe("--port and error handling", () => {
  // The helper must not take the answer of another process's mock on its port for its own server: a parallel test
  // process can bind the port between freePort() and the start (docs: the flaky `200 !== 201`).
  it("startServer does not take a foreign answer on its port for its own readiness", async () => {
    const decoy = http.createServer((_req, res) => res.end("{}"));
    await new Promise((resolve) => decoy.listen(0, "127.0.0.1", resolve));
    const taken = decoy.address().port;
    try {
      await assert.rejects(startServer({ port: taken }), /did not become ready/);
      // A port the helper chose itself is replaced by another one.
      const ports = [taken, await freePort()];
      const server = await startServer({ pickPort: async () => ports.shift() });
      try {
        assert.notEqual(server.port, taken);
        assert.equal((await server.get("/health")).json.status, "ready");
      } finally {
        await server.stop();
      }
    } finally {
      decoy.closeAllConnections();
      await new Promise((resolve) => decoy.close(resolve));
    }
  });

  // startServer() polls `port`; AI_DESKTOP_PORT is overridden to a different value,
  // so the server only answers there if the command-line flag won.
  for (const [label, makeArgs] of [
    ["--port N", (p) => ["--port", String(p)]],
    ["--port=N", (p) => [`--port=${p}`]],
  ]) {
    it(`${label} wins over AI_DESKTOP_PORT`, async () => {
      const port = await freePort();
      const decoy = await freePort();
      const server = await startServer({ port, args: makeArgs(port), env: { AI_DESKTOP_PORT: String(decoy) } });
      try {
        const res = await server.get("/health");
        assert.equal(res.status, 200);
      } finally {
        await server.stop();
      }
    });
  }

  // The program was called loomAI before: a person who set LOOMAI_PORT keeps a server on that port.
  it("still listens on the port of the old variable LOOMAI_PORT", async () => {
    const port = await freePort();
    const server = await startServer({ port, env: { AI_DESKTOP_PORT: "", LOOMAI_PORT: String(port) } });
    try {
      const res = await server.get("/health");
      assert.equal(res.status, 200);
    } finally {
      await server.stop();
    }
  });

  it("exits with 2 and says why on an invalid port", async () => {
    for (const bad of ["0", "70000", "abc", "-1", ""]) {
      const { code, output } = await runToExit(["--port", bad]);
      assert.equal(code, 2, `port '${bad}'`);
      assert.match(output, /invalid port/);
    }
  });

  it("exits with 2 on an unknown argument", async () => {
    const { code, output } = await runToExit(["--bogus"]);
    assert.equal(code, 2);
    assert.match(output, /unknown argument/);
  });

  it("exits with 1 when AI_DESKTOP_DASHBOARD_DIR does not exist", async () => {
    const { code, output } = await runToExit([], { AI_DESKTOP_PORT: String(await freePort()), AI_DESKTOP_DASHBOARD_DIR: "Z:/does/not/exist" });
    assert.equal(code, 1);
    assert.match(output, /nicht gefunden/);
  });
});
