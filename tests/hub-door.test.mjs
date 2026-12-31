// The door of the hub for sessions on other computers (docs/HUB.md): closed until the person opens it, on loopback only,
// and with the routes of the participants and nothing else. Tailscale Serve is a stand-in that does what it does: it hands
// a request on with the Host it was asked for.
import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { mkdtempSync, rmSync } from "node:fs";
import http from "node:http";
import net from "node:net";
import os from "node:os";
import path from "node:path";
import { after, before, describe, it } from "node:test";

import { binaryPath, freePort, NO_AUTH, request, startServer } from "./helpers/server.mjs";

const HOST = "pc.example-net.ts.net:8444";
const ADDRESS = `https://${HOST}`;
const bearer = (secret) => ({ Authorization: `Bearer ${secret}` });

describe("the door for other computers", () => {
  let dir;
  let server;
  let session;
  let door;
  const secrets = {};

  const put = (pathname, body, headers = session) => request(server.port, { method: "PUT", pathname, body, headers });
  const from = (pathname, { method = "GET", body, headers = {}, who } = {}) =>
    request(door, { method, pathname, body, headers: { Host: HOST, ...(who ? bearer(secrets[who]) : {}), ...headers } });
  const remote = async () => (await server.get("/hub")).json.remote;
  const refused = () => assert.rejects(from("/hub/me", { who: "away" }), { code: "ECONNREFUSED" });
  // Bytes as they are, and all that comes back until the connection is closed.
  const raw = (text) =>
    new Promise((resolve, reject) => {
      const socket = net.connect(door, "127.0.0.1", () => socket.write(text));
      let got = "";
      socket.on("data", (d) => (got += d));
      socket.on("error", reject);
      socket.on("close", () => resolve(got));
    });

  before(async () => {
    dir = mkdtempSync(path.join(os.tmpdir(), "ai-desktop-hub-door-"));
    server = await startServer({ configDir: dir });
    session = await server.session();
    door = await freePort();
    await put("/hub", { enabled: true });
    for (const [id, remote_ok] of [["away", true], ["home", false]]) {
      const res = await server.post("/hub/participants", { id, provider: "claude", private_ok: true, remote_ok }, session);
      secrets[id] = res.json.secret;
    }
    await put("/hub/orchestrator", { participant: "home", if_term: 0 });
  });
  after(async () => {
    await server?.stop();
    rmSync(dir, { recursive: true, force: true });
  });

  it("is closed at first, and only the person opens it", async () => {
    assert.deepEqual(await remote(), { open: false, address: "", port: 8091, listening: false, error: "" });
    await refused();
    const wish = { open: true, address: ADDRESS, port: door };
    for (const headers of [NO_AUTH, bearer(secrets.away)]) assert.equal((await put("/hub/remote", wish, headers)).status, 401);
    assert.equal((await server.put("/hub/remote", wish)).status, 401); // the control secret is not enough
    assert.equal((await put("/hub/remote", { ...wish, port: server.port })).status, 400);
    assert.equal((await put("/hub/remote", { ...wish, address: "https://pc.example-net.ts.net" })).status, 400);
    await refused();
    const res = await put("/hub/remote", wish);
    assert.equal(res.status, 200, res.text);
    assert.deepEqual(res.json.remote, { ...wish, listening: true, error: "" });
    assert.equal((await from("/hub/me", { who: "away" })).json.id, "away");
  });

  it("lets in only who may come from another computer, under the one name, and no web page", async () => {
    assert.equal((await from("/hub/me", { who: "home" })).status, 403);
    assert.equal((await server.get("/hub/me", bearer(secrets.home))).status, 200);
    assert.equal((await from("/hub/me")).status, 401);
    assert.equal((await from("/mcp", { method: "POST", body: { jsonrpc: "2.0", id: 1, method: "tools/list" }, who: "home" })).status, 403);
    for (const headers of [
      { Host: `127.0.0.1:${door}` },
      { Host: "pc.example-net.ts.net" },
      { Host: "evil.example" },
      { Origin: ADDRESS },
      { "Sec-Fetch-Site": "same-origin" },
      { "Tailscale-Funnel-Request": "?1" },
    ]) {
      assert.equal((await from("/hub/me", { who: "away", headers })).status, 403, JSON.stringify(headers));
    }
    // What a proxy says about the sender opens nothing.
    assert.equal((await from("/hub/me", { headers: { "Tailscale-User-Login": "me@example.com", "X-Forwarded-For": "127.0.0.1" } })).status, 401);
  });

  it("knows nothing of ai-desktop but the routes of a participant", async () => {
    for (const headers of [bearer(secrets.away), session]) {
      for (const [method, pathname] of [
        ["GET", "/"], ["GET", "/index.html"], ["GET", "/health"], ["GET", "/hub"], ["GET", "/hub/recent"], ["GET", "/hub/accounts"],
        ["PUT", "/hub"], ["PUT", "/hub/remote"], ["PUT", "/hub/orchestrator"], ["POST", "/hub/participants"], ["POST", "/session"],
        ["POST", "/ask"], ["POST", "/jobs"], ["GET", "/jobs"], ["GET", "/settings"], ["GET", "/keys"], ["GET", "/events"],
      ]) {
        const res = await from(pathname, { method, headers, body: method === "GET" ? undefined : {} });
        assert.equal(res.status, 404, `${method} ${pathname}`);
      }
    }
  });

  it("carries messages both ways, as routes and as tools", async () => {
    const sent = await from("/hub/messages", { method: "POST", who: "away", body: { to: "orchestrator", kind: "note", text: "from afar" } });
    assert.equal(sent.status, 201, sent.text);
    assert.equal((await server.get("/hub/messages", bearer(secrets.home))).json.messages[0].text, "from afar");
    await server.post("/hub/messages", { to: "away", kind: "note", text: "from home" }, bearer(secrets.home));
    const call = { jsonrpc: "2.0", id: 1, method: "tools/call", params: { name: "hub_inbox", arguments: {} } };
    const got = await from("/mcp", { method: "POST", who: "away", body: call });
    assert.match(got.json.result.content[0].text, /from home/);
  });

  it("answers no request that a proxy could read differently, and one for each connection", async () => {
    const head = `POST /hub/messages HTTP/1.1\r\nHost: ${HOST}\r\nAuthorization: Bearer ${secrets.away}\r\nContent-Type: application/json\r\n`;
    const second = `GET /hub/me HTTP/1.1\r\nHost: ${HOST}\r\nAuthorization: Bearer ${secrets.away}\r\n\r\n`;
    for (const odd of [
      "Content-Length: 4\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n\r\n",
      "Transfer-Encoding: gzip, chunked\r\n\r\n0\r\n\r\n",
      "Content-Length: 2\r\nContent-Length: 3\r\n\r\n{} ",
      `Host: evil.example\r\nContent-Length: 2\r\n\r\n{}`,
      "X-A: b%0d%0aX-B: c\r\nContent-Length: 2\r\n\r\n{}",
    ]) {
      const got = await raw(head + odd + second);
      assert.match(got, /^HTTP\/1\.1 400 /, odd);
      assert.equal(got.match(/HTTP\/1\.1/g).length, 1, odd);
    }
    assert.equal((await raw(second + second)).match(/HTTP\/1\.1/g).length, 1);
  });

  it("holds a permission taken back, a closed door and a hub turned off at once, and stands open again after a start", async () => {
    await put("/hub/participants/away", { remote_ok: false });
    assert.equal((await from("/hub/me", { who: "away" })).status, 403);
    await put("/hub/participants/away", { remote_ok: true });
    await put("/hub", { enabled: false });
    await refused();
    await put("/hub", { enabled: true });
    assert.equal((await from("/hub/me", { who: "away" })).status, 200);
    await server.stop();
    await refused();
    server = await startServer({ configDir: dir });
    session = await server.session();
    assert.equal((await from("/hub/me", { who: "away" })).status, 200);
    await put("/hub/remote", { open: false });
    await refused();
    assert.deepEqual(await remote(), { open: false, address: ADDRESS, port: door, listening: false, error: "" });
  });

  it("says when its port is taken, and another one helps", async () => {
    const other = http.createServer((_, res) => res.end()).listen(0, "127.0.0.1");
    await new Promise((r) => other.once("listening", r));
    try {
      const { port } = other.address();
      const { json } = await put("/hub/remote", { open: true, port });
      assert.equal(json.remote.listening, false);
      assert.match(json.remote.error, new RegExp(`port ${port} .*taken`));
      assert.equal((await put("/hub/remote", { port: door })).json.remote.listening, true);
    } finally {
      other.close();
    }
  });

  describe("the hook of a session there", () => {
    let serve;
    const started = new Set();
    // Without a hub.json: the ai-desktop of the other computer, which runs no server.
    function hook(secret, url, args = ["hub-wait"], input = { hook_event_name: "Stop" }) {
      const empty = path.join(dir, "elsewhere");
      const env = { ...process.env, AI_DESKTOP_CONFIG_DIR: empty, AI_DESKTOP_HUB_SECRET: secret, AI_DESKTOP_HUB_URL: url };
      const child = spawn(binaryPath(), args, { env, stdio: ["pipe", "pipe", "pipe"] });
      started.add(child);
      let err = "";
      child.stderr.on("data", (d) => (err += d));
      child.stdin.on("error", () => {});
      child.stdin.end(JSON.stringify(input));
      return new Promise((resolve) => child.on("close", (code) => resolve({ code, err })));
    }
    const url = () => `http://127.0.0.1:${serve.address().port}`;

    before(async () => {
      serve = http.createServer((req, res) => {
        const headers = { ...req.headers, host: HOST };
        const on = http.request({ host: "127.0.0.1", port: door, method: req.method, path: req.url, headers }, (answer) => {
          res.writeHead(answer.statusCode, answer.headers);
          answer.pipe(res);
        });
        on.on("error", () => res.writeHead(502).end());
        req.pipe(on);
      });
      await new Promise((r) => serve.listen(0, "127.0.0.1", r));
    });
    after(() => {
      for (const child of started) child.kill();
      serve.close();
      serve.closeAllConnections();
    });

    it("is woken over the address of the hub, also after the door was closed for a while", async () => {
      const inbox = (await from("/hub/messages", { who: "away" })).json.messages.map((m) => m.seq);
      if (inbox.length) await from("/hub/messages/ack", { method: "POST", who: "away", body: { seqs: inbox } });
      const done = hook(secrets.away, url());
      const listens = async () => (await server.get("/hub")).json.participants.find((p) => p.id === "away").wakeable;
      for (const end = Date.now() + 15000; !(await listens()); await new Promise((r) => setTimeout(r, 100))) assert.ok(Date.now() < end);
      await put("/hub/remote", { open: false });
      await new Promise((r) => setTimeout(r, 3500));
      await put("/hub/remote", { open: true });
      await server.post("/hub/messages", { to: "away", kind: "note", text: "wake up" }, bearer(secrets.home));
      const { code, err } = await done;
      assert.equal(code, 2, err);
      assert.match(err, /1 unread message for you, from: home\./);
      assert.doesNotMatch(err, /wake up/);
    });

    it("tells the limits there", async () => {
      const limits = { rate_limits: { five_hour: { used_percentage: 37, resets_at: Math.floor(Date.now() / 1000) + 3600 } } };
      assert.equal((await hook(secrets.away, url(), ["hub-limits"], limits)).code, 0);
      const { accounts } = (await server.get("/hub/accounts", session)).json;
      assert.equal(accounts.find((a) => a.participants[0].id === "away").used_percentage, 37);
    });

    it("ends with the reason when it may not come in, and sends the secret nowhere without encryption", async () => {
      const home = await hook(secrets.home, url());
      assert.equal(home.code, 1);
      assert.match(home.err, /may not connect from another computer/);
      const plain = await hook(secrets.away, "http://pc.example-net.ts.net:8444");
      assert.equal(plain.code, 1);
      assert.match(plain.err, /https:\/\//);
    });
  });
});
