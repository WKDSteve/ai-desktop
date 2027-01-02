// The door-only login of a mobile device (ai mobil), end to end (MTST-01): the person enrolls a device at the dashboard,
// the device signs a challenge with its non-exportable WebCrypto key and gets a short-lived token, and none of that lets
// it reach the management API. Tailscale Serve is the stand-in it is elsewhere: it hands a request on with the Host asked.
import assert from "node:assert/strict";
import { webcrypto as wc } from "node:crypto";
import { mkdtempSync, rmSync } from "node:fs";
import http from "node:http";
import os from "node:os";
import path from "node:path";
import { after, before, describe, it } from "node:test";

import { freePort, NO_AUTH, request, startServer } from "./helpers/server.mjs";

const HOST = "pc.example-net.ts.net:8444";
const ADDRESS = `https://${HOST}`;
const b64url = (buf) => Buffer.from(buf).toString("base64url");

// A P-256 key pair standing in for a device's non-exportable WebCrypto key, and the SPKI the hub stores.
async function device() {
  const pair = await wc.subtle.generateKey({ name: "ECDSA", namedCurve: "P-256" }, true, ["sign", "verify"]);
  const spki = b64url(await wc.subtle.exportKey("spki", pair.publicKey));
  const sign = async (challengeB64url) => {
    const msg = Buffer.from(challengeB64url, "base64url");
    const raw = await wc.subtle.sign({ name: "ECDSA", hash: "SHA-256" }, pair.privateKey, msg);
    return b64url(raw); // WebCrypto gives raw r||s (64 bytes), which the hub accepts
  };
  return { spki, sign };
}

describe("the mobile device login at the door", () => {
  let dir;
  let server;
  let session;
  let door;

  const put = (pathname, body, headers = session) => request(server.port, { method: "PUT", pathname, body, headers });
  const at = (pathname, { method = "POST", body, headers = {} } = {}) =>
    request(door, { method, pathname, body, headers: { Host: HOST, ...headers } });

  before(async () => {
    dir = mkdtempSync(path.join(os.tmpdir(), "ai-desktop-mobile-auth-"));
    server = await startServer({ configDir: dir });
    session = await server.session();
    door = await freePort();
    await put("/hub", { enabled: true });
    await put("/hub/remote", { open: true, address: ADDRESS, port: door });
  });
  after(async () => {
    await server?.stop();
    rmSync(dir, { recursive: true, force: true });
  });

  it("enrolls a device only for the dashboard session", async () => {
    const d = await device();
    const body = { id: "phone", name: "My phone", pubkey: d.spki, tier: "read" };
    // The control secret is not enough, and a browser page is refused; only the dashboard session enrolls.
    assert.equal((await server.post("/hub/participants/device", body)).status, 401);
    assert.equal((await server.post("/hub/participants/device", body, NO_AUTH)).status, 401);
    assert.equal((await server.post("/hub/participants/device", body, session)).status, 201);
    // A bad tier or a key that is not base64url is refused.
    assert.equal((await server.post("/hub/participants/device", { ...body, id: "p2", tier: "root" }, session)).status, 400);
    assert.equal((await server.post("/hub/participants/device", { ...body, id: "p2", pubkey: "not base64url!" }, session)).status, 400);
  });

  it("signs a challenge and gets a door token, and a wrong signature or id fails the same way", async () => {
    const d = await device();
    await server.post("/hub/participants/device", { id: "sign-ok", pubkey: d.spki, tier: "ask" }, session);

    const hello = await at("/hub/m/hello", { body: { id: "sign-ok" } });
    assert.equal(hello.status, 200, hello.text);
    const challenge = hello.json.challenge;
    assert.ok(challenge && challenge.length >= 40);

    const login = await at("/hub/m/login", { body: { id: "sign-ok", challenge, signature: await d.sign(challenge) } });
    assert.equal(login.status, 200, login.text);
    assert.equal(login.json.tier, "ask");
    assert.match(login.json.token, /^[0-9a-f]{64}$/);

    // A challenge is one-time: the same one cannot be spent twice.
    assert.equal((await at("/hub/m/login", { body: { id: "sign-ok", challenge, signature: await d.sign(challenge) } })).status, 401);

    // A fresh challenge signed by the wrong key fails, and so does an unknown id -- both a uniform 401, no oracle.
    const other = await device();
    const h2 = await at("/hub/m/hello", { body: { id: "sign-ok" } });
    assert.equal((await at("/hub/m/login", { body: { id: "sign-ok", challenge: h2.json.challenge, signature: await other.sign(h2.json.challenge) } })).status, 401);
    const h3 = await at("/hub/m/hello", { body: { id: "ghost" } });
    assert.equal(h3.status, 200); // a challenge is handed out even for an unknown id
    assert.equal((await at("/hub/m/login", { body: { id: "ghost", challenge: h3.json.challenge, signature: await d.sign(h3.json.challenge) } })).status, 401);
  });

  it("gives the device no reach into the management API", async () => {
    const d = await device();
    await server.post("/hub/participants/device", { id: "reach", pubkey: d.spki, tier: "approve" }, session);
    const hello = await at("/hub/m/hello", { body: { id: "reach" } });
    const login = await at("/hub/m/login", { body: { id: "reach", challenge: hello.json.challenge, signature: await d.sign(hello.json.challenge) } });
    const token = login.json.token;
    // The door token is not a participant secret: the participant routes refuse it.
    assert.equal((await at("/hub/me", { method: "GET", headers: { Authorization: `Bearer ${token}` } })).status, 401);
    // And it is not a dashboard session either: the management API on the main server refuses it.
    assert.equal((await server.get("/hub/me", { Authorization: `Bearer ${token}` })).status, 401);
  });

  it("reads a device-safe snapshot and only the non-private history", async () => {
    // A public and a private message in the hub, sent by the orchestrator to a worker through the door.
    const bearer = (secret) => ({ Authorization: `Bearer ${secret}` });
    const mk = async (id, remote_ok) =>
      (await server.post("/hub/participants", { id, provider: "claude", private_ok: true, remote_ok }, session)).json.secret;
    await mk("boss", true);
    const hand = await mk("hand", true);
    await put("/hub/orchestrator", { participant: "boss", if_term: 0 });
    // A worker's report to the role needs no term, so it is the simplest way to get a public and a private message in.
    const send = (text, priv) =>
      at("/hub/messages", { body: { to: "orchestrator", kind: "report", text, private: priv }, headers: bearer(hand) });
    await send("public task text", false);
    await send("secret task text", true);

    // A read device signs in and reads.
    const d = await device();
    await server.post("/hub/participants/device", { id: "reader", pubkey: d.spki, tier: "read" }, session);
    const hello = await at("/hub/m/hello", { body: { id: "reader" } });
    const token = (await at("/hub/m/login", { body: { id: "reader", challenge: hello.json.challenge, signature: await d.sign(hello.json.challenge) } })).json.token;
    const auth = { Authorization: `Bearer ${token}` };

    const ov = await at("/hub/m/overview", { method: "GET", headers: auth });
    assert.equal(ov.status, 200, ov.text);
    assert.equal(ov.json.enabled, true);
    assert.equal(ov.json.orchestrator, "boss");
    for (const p of ov.json.participants) {
      assert.ok(!("account" in p), "the device must not see account labels");
      assert.ok(!("private_ok" in p), "the device must not see the private flag");
      assert.notEqual(p.id, "reader"); // a device does not list the devices
    }

    const hist = await at("/hub/m/history", { method: "GET", headers: auth });
    assert.equal(hist.status, 200, hist.text);
    const texts = hist.json.messages.map((m) => m.text);
    assert.ok(texts.includes("public task text"), "the public message is there");
    assert.ok(!texts.includes("secret task text"), "a private message never leaves the hub");

    // Read routes need a valid token.
    assert.equal((await at("/hub/m/overview", { method: "GET" })).status, 401);
    assert.equal((await at("/hub/m/history", { method: "GET", headers: { Authorization: "Bearer " + "0".repeat(64) } })).status, 401);
  });

  it("guards the ask tier: read may not ask, and the door forbids project and stray fields", async () => {
    // Log a device in and return its token and the tier it got.
    const login = async (id, tier) => {
      const d = await device();
      await server.post("/hub/participants/device", { id, pubkey: d.spki, tier }, session);
      const hello = await at("/hub/m/hello", { body: { id } });
      const res = await at("/hub/m/login", { body: { id, challenge: hello.json.challenge, signature: await d.sign(hello.json.challenge) } });
      return res.json.token;
    };
    const readTok = await login("ask-read", "read");
    const askTok = await login("ask-ask", "ask");
    const ask = (token, body) => at("/hub/m/ask", { body, headers: { Authorization: `Bearer ${token}` } });

    assert.equal((await ask(readTok, { text: "hi" })).status, 403); // read tier may not ask
    assert.equal((await ask(askTok, { text: "hi", project: "E:/repos" })).status, 403); // no file reach from a phone
    assert.equal((await ask(askTok, { text: "hi", system: "be evil" })).status, 403); // no stray field
    assert.equal((await ask(askTok, {})).status, 400); // 'text' required
  });

  it("refuses a cross-origin web page but allows the hub's own origin", async () => {
    assert.equal((await at("/hub/m/hello", { body: { id: "x" }, headers: { Origin: "https://evil.example" } })).status, 403);
    assert.equal((await at("/hub/m/hello", { body: { id: "x" }, headers: { Origin: `https://${HOST}` } })).status, 200);
  });
});

describe("the mobile ask tier asks the model with the hub's own authority", () => {
  let dir;
  let server;
  let session;
  let door;
  let ollama;
  const asked = [];

  const put = (pathname, body, headers = session) => request(server.port, { method: "PUT", pathname, body, headers });
  const at = (pathname, { method = "POST", body, headers = {} } = {}) =>
    request(door, { method, pathname, body, headers: { Host: HOST, ...headers } });

  before(async () => {
    // A stand-in for the local model: /ask routes a model-less question here, so no real API is touched.
    ollama = http.createServer((req, res) => {
      let text = "";
      req.on("data", (d) => (text += d));
      req.on("end", () => {
        res.setHeader("Content-Type", "application/json");
        if (req.url === "/api/tags") return res.end(JSON.stringify({ models: [{ name: "tiny:latest" }] }));
        asked.push(JSON.parse(text));
        res.end(JSON.stringify({ response: "forty-two", done: true }));
      });
    });
    await new Promise((r) => ollama.listen(0, "127.0.0.1", r));
    dir = mkdtempSync(path.join(os.tmpdir(), "ai-desktop-mobile-ask-"));
    server = await startServer({
      configDir: dir,
      env: { AI_DESKTOP_OLLAMA_HOST: `http://127.0.0.1:${ollama.address().port}`, AI_DESKTOP_DEFAULT_MODEL: "tiny:latest" },
    });
    session = await server.session();
    door = await freePort();
    await put("/hub", { enabled: true });
    await put("/hub/remote", { open: true, address: ADDRESS, port: door });
  });
  after(async () => {
    await server?.stop();
    ollama?.close();
    rmSync(dir, { recursive: true, force: true });
  });

  it("an ask-tier device gets a model answer, and the question carried no project", async () => {
    const pair = await wc.subtle.generateKey({ name: "ECDSA", namedCurve: "P-256" }, true, ["sign", "verify"]);
    const spki = b64url(await wc.subtle.exportKey("spki", pair.publicKey));
    await server.post("/hub/participants/device", { id: "asker", pubkey: spki, tier: "ask" }, session);
    const hello = await at("/hub/m/hello", { body: { id: "asker" } });
    const sig = b64url(await wc.subtle.sign({ name: "ECDSA", hash: "SHA-256" }, pair.privateKey, Buffer.from(hello.json.challenge, "base64url")));
    const token = (await at("/hub/m/login", { body: { id: "asker", challenge: hello.json.challenge, signature: sig } })).json.token;

    const res = await at("/hub/m/ask", { body: { text: "what is 6 times 7?" }, headers: { Authorization: `Bearer ${token}` } });
    assert.equal(res.status, 200, res.text);
    assert.match(res.json.text, /forty-two/);
    assert.equal(asked.length, 1, "the model was asked once");
    assert.ok(!("project" in asked[0]) && !("files" in asked[0]), "the question reached the model without any project");
  });
});

describe("the mobile approve tier releases a waiting role request with a WebAuthn confirmation", () => {
  const MODERN = "2026-07-28";
  const META = {
    "io.modelcontextprotocol/protocolVersion": MODERN,
    "io.modelcontextprotocol/clientCapabilities": {},
    "io.modelcontextprotocol/clientInfo": { name: "test", version: "1" },
  };
  let dir;
  let server;
  let session;
  let door;
  const secrets = {};

  const put = (pathname, body, headers = session) => request(server.port, { method: "PUT", pathname, body, headers });
  const at = (pathname, { method = "POST", body, headers = {} } = {}) =>
    request(door, { method, pathname, body, headers: { Host: HOST, ...headers } });
  // A worker asks for the role over the door via MCP, which creates the request the person (the phone) then approves.
  const requestRole = (who, to) =>
    at("/mcp", {
      body: { jsonrpc: "2.0", id: 7, method: "tools/call", params: { name: "hub_request_role", arguments: { to }, _meta: META } },
      headers: { Authorization: `Bearer ${secrets[who]}`, "MCP-Protocol-Version": MODERN, "Mcp-Method": "tools/call", "Mcp-Name": "hub_request_role" },
    });

  // An approve-tier device with a login key and a separately registered WebAuthn passkey.
  async function approveDevice(id) {
    const login = await wc.subtle.generateKey({ name: "ECDSA", namedCurve: "P-256" }, true, ["sign", "verify"]);
    const passkey = await wc.subtle.generateKey({ name: "ECDSA", namedCurve: "P-256" }, true, ["sign", "verify"]);
    await server.post("/hub/participants/device", { id, pubkey: b64url(await wc.subtle.exportKey("spki", login.publicKey)), tier: "approve" }, session);
    const hello = await at("/hub/m/hello", { body: { id } });
    const sig = b64url(await wc.subtle.sign({ name: "ECDSA", hash: "SHA-256" }, login.privateKey, Buffer.from(hello.json.challenge, "base64url")));
    const token = (await at("/hub/m/login", { body: { id, challenge: hello.json.challenge, signature: sig } })).json.token;
    const auth = { Authorization: `Bearer ${token}` };
    await at("/hub/m/passkey", { body: { pubkey: b64url(await wc.subtle.exportKey("spki", passkey.publicKey)) }, headers: auth });
    // Build and sign a WebAuthn assertion for a given challenge, with optional overrides for the negative cases.
    const assert1 = async (challenge, { origin = `https://${HOST}`, flags = 0x05, count = 1 } = {}) => {
      const { createHash } = await import("node:crypto");
      const rpIdHash = createHash("sha256").update(HOST.split(":")[0]).digest();
      const authData = Buffer.concat([rpIdHash, Buffer.from([flags]), Buffer.from([0, 0, 0, count])]);
      const clientData = Buffer.from(JSON.stringify({ type: "webauthn.get", challenge, origin }));
      const clientHash = createHash("sha256").update(clientData).digest();
      const signature = await wc.subtle.sign({ name: "ECDSA", hash: "SHA-256" }, passkey.privateKey, Buffer.concat([authData, clientHash]));
      return { clientDataJSON: b64url(clientData), authenticatorData: b64url(authData), signature: b64url(signature) };
    };
    return { auth, assert1 };
  }

  before(async () => {
    dir = mkdtempSync(path.join(os.tmpdir(), "ai-desktop-mobile-approve-"));
    server = await startServer({ configDir: dir });
    session = await server.session();
    door = await freePort();
    await put("/hub", { enabled: true });
    await put("/hub/remote", { open: true, address: ADDRESS, port: door });
    for (const [id, remote_ok] of [["boss", true], ["worker", true]]) {
      secrets[id] = (await server.post("/hub/participants", { id, provider: "claude", private_ok: true, remote_ok }, session)).json.secret;
    }
    await put("/hub/orchestrator", { participant: "boss", if_term: 0 });
  });
  after(async () => {
    await server?.stop();
    rmSync(dir, { recursive: true, force: true });
  });

  it("moves the role to the request's own target on a verified yes, and the phone names no target", async () => {
    assert.equal((await requestRole("worker", "worker")).status, 200);
    const dev = await approveDevice("approver");

    const hello = await at("/hub/m/approve/hello", { body: {}, headers: dev.auth });
    assert.equal(hello.status, 200, hello.text);
    assert.equal(hello.json.to, "worker");
    const a = await dev.assert1(hello.json.challenge);
    const res = await at("/hub/m/approve", { body: { decision: "yes", challenge: hello.json.challenge, ...a }, headers: dev.auth });
    assert.equal(res.status, 200, res.text);
    // The hub acted with its own authority: the role actually moved to the request's target.
    assert.equal((await server.get("/hub", session)).json.orchestrator, "worker");
  });

  it("refuses a confirmation for the wrong origin, a spent challenge, and a lower tier", async () => {
    // Put the role back to boss and have worker ask again.
    await put("/hub/orchestrator", { participant: "boss", if_term: (await server.get("/hub", session)).json.term });
    assert.equal((await requestRole("worker", "worker")).status, 200);
    const dev = await approveDevice("approver2");

    const hello = await at("/hub/m/approve/hello", { body: {}, headers: dev.auth });
    const wrong = await dev.assert1(hello.json.challenge, { origin: "https://evil.example" });
    assert.equal((await at("/hub/m/approve", { body: { decision: "yes", challenge: hello.json.challenge, ...wrong }, headers: dev.auth })).status, 403);
    // The challenge is spent now (one-time): a correct assertion on it is refused too.
    const good = await dev.assert1(hello.json.challenge);
    assert.equal((await at("/hub/m/approve", { body: { decision: "yes", challenge: hello.json.challenge, ...good }, headers: dev.auth })).status, 409);

    // A read-tier device may not even ask for an approve challenge.
    const r = await wc.subtle.generateKey({ name: "ECDSA", namedCurve: "P-256" }, true, ["sign", "verify"]);
    await server.post("/hub/participants/device", { id: "ro", pubkey: b64url(await wc.subtle.exportKey("spki", r.publicKey)), tier: "read" }, session);
    const h = await at("/hub/m/hello", { body: { id: "ro" } });
    const s = b64url(await wc.subtle.sign({ name: "ECDSA", hash: "SHA-256" }, r.privateKey, Buffer.from(h.json.challenge, "base64url")));
    const tok = (await at("/hub/m/login", { body: { id: "ro", challenge: h.json.challenge, signature: s } })).json.token;
    assert.equal((await at("/hub/m/approve/hello", { body: {}, headers: { Authorization: `Bearer ${tok}` } })).status, 403);
  });
});

describe("the mobile pairing by one-time code (MOB-04)", () => {
  let dir;
  let server;
  let session;
  let door;

  const put = (pathname, body, headers = session) => request(server.port, { method: "PUT", pathname, body, headers });
  const at = (pathname, { method = "POST", body, headers = {} } = {}) =>
    request(door, { method, pathname, body, headers: { Host: HOST, ...headers } });

  before(async () => {
    dir = mkdtempSync(path.join(os.tmpdir(), "ai-desktop-mobile-pair-"));
    server = await startServer({ configDir: dir });
    session = await server.session();
    door = await freePort();
    await put("/hub", { enabled: true });
    await put("/hub/remote", { open: true, address: ADDRESS, port: door });
  });
  after(async () => {
    await server?.stop();
    rmSync(dir, { recursive: true, force: true });
  });

  it("only the dashboard session opens a pairing, and the code carries the id and tier the person chose", async () => {
    const body = { id: "tablet", name: "Kitchen tablet", tier: "ask" };
    assert.equal((await server.post("/hub/pair", body)).status, 401); // the control secret is not the session
    assert.equal((await server.post("/hub/pair", body, NO_AUTH)).status, 401); // a page is refused
    assert.equal((await server.post("/hub/pair", { id: "x", tier: "root" }, session)).status, 400); // a made-up tier
    assert.equal((await server.post("/hub/pair", { tier: "read" }, session)).status, 400); // the id is required
    const made = await server.post("/hub/pair", body, session);
    assert.equal(made.status, 200, made.text);
    assert.deepEqual([made.json.id, made.json.tier, made.json.expires_in], ["tablet", "ask", 60]);
    assert.ok(typeof made.json.code === "string" && made.json.code.length >= 16);
  });

  it("a device redeems the code with only its public key; the hub sets id, name and tier, not the device", async () => {
    const made = await server.post("/hub/pair", { id: "tablet2", name: "Tablet", tier: "ask" }, session);
    const code = made.json.code;
    const d = await device();
    // A browser page cannot redeem; a missing field is refused.
    assert.equal(
      (await at("/hub/m/pair", { body: { code, pubkey: d.spki }, headers: { Origin: "https://evil.example" } })).status,
      403,
    );
    assert.equal((await at("/hub/m/pair", { body: { code } })).status, 400); // pubkey required
    // The device tries to name itself "hacker" at tier "approve": both are ignored, the code decides.
    const paired = await at("/hub/m/pair", { body: { code, pubkey: d.spki, id: "hacker", tier: "approve" } });
    assert.equal(paired.status, 201, paired.text);
    assert.equal(paired.json.id, "tablet2");
    // It is a real device now: it signs in, and its tier is the person's "ask" (read passes, approve does not).
    const hello = await at("/hub/m/hello", { body: { id: "tablet2" } });
    const login = await at("/hub/m/login", {
      body: { id: "tablet2", challenge: hello.json.challenge, signature: await d.sign(hello.json.challenge) },
    });
    const auth = { Authorization: `Bearer ${login.json.token}` };
    assert.equal((await at("/hub/m/overview", { method: "GET", headers: auth })).status, 200);
    assert.equal((await at("/hub/m/approve/hello", { body: {}, headers: auth })).status, 403);
  });

  it("a code works once; an unknown, used or expired code fails the same way (no oracle)", async () => {
    const made = await server.post("/hub/pair", { id: "tablet3", tier: "read" }, session);
    const code = made.json.code;
    const d = await device();
    assert.equal((await at("/hub/m/pair", { body: { code, pubkey: d.spki } })).status, 201); // first use
    const again = await at("/hub/m/pair", { body: { code, pubkey: d.spki } }); // spent
    const unknown = await at("/hub/m/pair", { body: { code: "ZmFrZS1jb2Rl", pubkey: d.spki } }); // never issued
    assert.equal(again.status, 401);
    assert.equal(unknown.status, 401);
    assert.equal(again.text, unknown.text); // the same refusal for spent and unknown
  });
});
