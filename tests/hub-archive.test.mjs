// The archive of the hub over the real server and a real git repository (docs/HUB.md "The archive"): off at first, for the
// person only, and no secret ever in it. The files and the git part are tested in tests/unit/test_hub_archive.cpp.
import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import os from "node:os";
import path from "node:path";
import { after, before, describe, it } from "node:test";

import { request, startServer } from "./helpers/server.mjs";

describe("the archive", () => {
  let dir;
  let vault;
  let origin;
  let server;
  let session;
  let secret;

  const git = (where, ...args) => execFileSync("git", ["-C", where, ...args], { encoding: "utf8", stdio: ["ignore", "pipe", "pipe"] });
  const put = (body, headers = session) => request(server.port, { method: "PUT", pathname: "/hub/archive", body, headers });
  const state = async () => (await server.get("/hub/archive", session)).json;
  async function settled(good) {
    for (const end = Date.now() + 60_000; Date.now() < end; await new Promise((r) => setTimeout(r, 50))) {
      const now = await state();
      if (!now.busy && good(now)) return now;
    }
    assert.fail("the archive did not get there: " + JSON.stringify(await state()));
  }

  before(async () => {
    dir = mkdtempSync(path.join(os.tmpdir(), "ai-desktop-hub-archive-"));
    origin = path.join(dir, "origin.git");
    vault = path.join(dir, "vault");
    git(dir, "init", "--quiet", "--bare", "--initial-branch=main", origin);
    git(dir, "clone", "--quiet", origin, vault);
    git(vault, "checkout", "--quiet", "-B", "main");
    for (const [key, value] of [["user.name", "Test"], ["user.email", "test@example.com"], ["commit.gpgsign", "false"], ["core.hooksPath", "none"]]) {
      git(vault, "config", key, value);
    }
    // A folder with an umlaut in front of git in PATH ended the server on Windows.
    const umlaut = path.join(dir, "J\u00f6rg");
    mkdirSync(umlaut);
    const name = Object.keys(process.env).find((key) => key.toUpperCase() === "PATH");
    server = await startServer({ configDir: path.join(dir, "config"), env: { [name]: umlaut + path.delimiter + process.env[name] } });
    session = await server.session();
    await request(server.port, { method: "PUT", pathname: "/hub", body: { enabled: true }, headers: session });
    for (const id of ["boss", "worker"]) {
      const made = await server.post("/hub/participants", { id, provider: "claude", private_ok: true }, session);
      if (id === "worker") secret = made.json.secret;
    }
    await request(server.port, { method: "PUT", pathname: "/hub/orchestrator", body: { participant: "boss", if_term: 0 }, headers: session });
  });
  after(async () => {
    await server?.stop();
    rmSync(dir, { recursive: true, force: true });
  });

  it("is off, and only the person sees or changes it", async () => {
    assert.deepEqual(await state(), { on: false, folder: "", name: "", texts: false, busy: false, saved: "", error: "" });
    for (const headers of [{}, { Authorization: `Bearer ${secret}` }]) {
      assert.equal((await put({ name: "pc" }, headers)).status, 401);
      assert.equal((await request(server.port, { pathname: "/hub/archive", headers })).status, 401);
      assert.equal((await request(server.port, { method: "POST", pathname: "/hub/archive", body: {}, headers })).status, 401);
    }
    assert.equal((await server.post("/hub/archive", {}, session)).status, 409);
    assert.equal(JSON.stringify((await server.get("/hub")).json).includes("archive"), false);
  });

  it("takes only a marked repository", async () => {
    const res = await put({ on: true, folder: vault, name: "pc-one" });
    assert.equal(res.status, 400);
    assert.match(res.json.error.message, /ai-vault\.json/);
    const device = await put({ name: "nul" });
    assert.equal(device.status, 400);
    assert.match(device.json.error.message, /Windows/);
    assert.equal((await state()).on, false);
  });

  it("pushes who takes part and the log, no secret and no text", async () => {
    writeFileSync(path.join(vault, "ai-vault.json"), '{"ai_vault": 1}\n');
    git(vault, "add", ".");
    git(vault, "commit", "--quiet", "-m", "start");
    git(vault, "push", "--quiet", "-u", "origin", "main");
    const sent = await server.post("/hub/messages", { to: "orchestrator", kind: "note", text: "the-text-itself" }, { Authorization: `Bearer ${secret}` });
    assert.equal(sent.status, 201);

    assert.equal((await put({ on: true, folder: vault, name: "pc-one" })).status, 200);
    await settled((s) => s.saved !== "" || s.error !== "").then((s) => assert.equal(s.error, ""));
    const config = git(origin, "show", "main:hosts/pc-one/config.json");
    assert.deepEqual(JSON.parse(config).participants.map((p) => p.id), ["boss", "worker"]);
    assert.equal(JSON.parse(config).orchestrator, "boss");
    assert.doesNotMatch(config, /secret|sha256|[0-9a-f]{64}/);
    const files = git(origin, "ls-tree", "-r", "--name-only", "main").trim().split("\n");
    const logs = files.filter((f) => /^hosts\/pc-one\/log\/\d{4}-\d\d\.jsonl$/.test(f));
    assert.ok(logs.length >= 1);
    const log = logs.map((f) => git(origin, "show", "main:" + f)).join("");
    assert.match(log, /"kind":"note"/);
    assert.doesNotMatch(log, /the-text-itself/);
  });

  it("says what went wrong, and the next time goes on from that", async () => {
    mkdirSync(path.join(vault, ".git", "rebase-merge"));
    assert.equal((await server.post("/hub/archive", {}, session)).status, 202);
    await settled((s) => /under way/.test(s.error));
    rmSync(path.join(vault, ".git", "rebase-merge"), { recursive: true });
    await server.post("/hub/archive", {}, session);
    await settled((s) => s.error === "");
  });
});
