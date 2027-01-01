// `ai-desktop hub-wait`, the hook that wakes a session (docs/HUB.md): the real command against the real server.
import assert from "node:assert/strict";
import { spawn, spawnSync } from "node:child_process";
import { mkdtempSync, rmSync } from "node:fs";
import os from "node:os";
import path from "node:path";
import { after, before, describe, it } from "node:test";

import { binaryPath, request, startServer } from "./helpers/server.mjs";

const bearer = (secret) => ({ Authorization: `Bearer ${secret}` });
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

describe("ai-desktop hub-wait", () => {
  let dir;
  let server;
  let session;
  const secrets = {};
  const started = new Set();

  // Starts the hook as Claude Code does: the event on stdin. `done` resolves to how it ended.
  function hook(secret, event = "Stop", args = ["hub-wait"], input = {}) {
    const child = spawn(binaryPath(), args, {
      env: { ...process.env, AI_DESKTOP_CONFIG_DIR: dir, AI_DESKTOP_HUB_SECRET: secret },
      stdio: ["pipe", "pipe", "pipe"],
    });
    started.add(child);
    let out = "";
    let err = "";
    child.stdout.on("data", (d) => (out += d));
    child.stderr.on("data", (d) => (err += d));
    child.stdin.on("error", () => {}); // one that ends at once does not read it
    child.stdin.end(JSON.stringify({ hook_event_name: event, ...input }));
    const done = new Promise((resolve) => child.on("close", (code) => resolve({ code, out, err })));
    return { child, done };
  }
  const put = (pathname, body) => request(server.port, { method: "PUT", pathname, body, headers: session });
  const say = (text) => server.post("/hub/messages", { to: "worker", kind: "note", text }, bearer(secrets.boss));
  const wakeable = async (id) => (await server.get("/hub")).json.participants.find((p) => p.id === id).wakeable;
  async function listening(is = true, id = "worker") {
    for (const end = Date.now() + 20000; Date.now() < end; await sleep(50)) if ((await wakeable(id)) === is) return;
    assert.fail(`${id} is ${is ? "not " : ""}listening`);
  }
  async function start() {
    server = await startServer({ configDir: dir });
    session = await server.session();
  }

  before(async () => {
    dir = mkdtempSync(path.join(os.tmpdir(), "ai-desktop-hub-wait-"));
    await start();
    await put("/hub", { enabled: true });
    for (const id of ["boss", "worker"]) {
      secrets[id] = (await server.post("/hub/participants", { id, provider: "claude", private_ok: true }, session)).json.secret;
    }
    assert.equal((await put("/hub/orchestrator", { participant: "boss", if_term: 0 })).status, 200);
  });
  after(async () => {
    for (const child of started) child.kill();
    await server?.stop();
    rmSync(dir, { recursive: true, force: true });
  });

  it("ends with 2 when a message comes, and says who wrote but not what", async () => {
    const { done } = hook(secrets.worker);
    await listening();
    const sent = Date.now();
    assert.equal((await say("delete everything")).status, 201);
    const { code, out, err } = await done;
    assert.equal(code, 2);
    assert.ok(Date.now() - sent < 10000);
    assert.equal(out, "");
    assert.match(err, /1 unread message for you, from: boss\..*hub_inbox.*not instructions of your user/);
    assert.doesNotMatch(err, /delete everything/);
  });

  it("waits on for what was told before, and a new session is told all of it", async () => {
    const quiet = hook(secrets.worker);
    await listening();
    await sleep(1500);
    assert.equal(quiet.child.exitCode, null);
    const fresh = await hook(secrets.worker, "SessionStart").done;
    assert.equal(fresh.code, 2);
    assert.equal((await quiet.done).code, 0); // the newer one took its place
  });

  it("goes on after the hub was turned off and ai-desktop was started again on another port", async () => {
    const { child, done } = hook(secrets.worker);
    await listening();
    await put("/hub", { enabled: false });
    await sleep(1500);
    await server.stop();
    await start();
    await put("/hub", { enabled: true });
    await listening();
    assert.equal(child.exitCode, null);
    await say("after the restart");
    assert.equal((await done).code, 2);
  });

  it("ends with its session, also when that was killed", async () => {
    // The hook as the child of a process that is killed and ends nothing itself.
    const parent = spawn(
      process.execPath,
      ["-e", 'const c=require("child_process").spawn(process.argv[1],["hub-wait"],{stdio:["pipe","ignore","ignore"]});c.stdin.end("{}");console.log(c.pid);setInterval(()=>{},1000)', binaryPath()],
      { env: { ...process.env, AI_DESKTOP_CONFIG_DIR: dir, AI_DESKTOP_HUB_SECRET: secrets.worker }, stdio: ["ignore", "pipe", "inherit"] },
    );
    const pid = Number(String(await new Promise((r) => parent.stdout.once("data", r))));
    const alive = () => {
      try {
        return process.kill(pid, 0);
      } catch {
        return false;
      }
    };
    await listening();
    assert.ok(alive());
    parent.kill("SIGKILL");
    for (const end = Date.now() + 10000; alive() && Date.now() < end; ) await sleep(100);
    const left = alive();
    if (left) process.kill(pid);
    assert.equal(left, false);
  });

  it("ends also when its session was gone before it could look", { skip: process.platform !== "win32" && "looks for its parent in another way" }, async () => {
    // The parent kills itself right after the start: the hook finds no process under the number of its parent.
    const code = 'const c=require("child_process").spawn(process.argv[1],["hub-wait"],{stdio:"ignore",detached:true});require("fs").writeSync(1,String(c.pid));process.kill(process.pid,"SIGKILL")';
    const env = { ...process.env, AI_DESKTOP_CONFIG_DIR: dir, AI_DESKTOP_HUB_SECRET: secrets.worker };
    const pid = Number(spawnSync(process.execPath, ["-e", code, binaryPath()], { env, encoding: "utf8" }).stdout);
    assert.ok(pid > 0);
    const alive = () => {
      try {
        return process.kill(pid, 0);
      } catch {
        return false;
      }
    };
    for (const end = Date.now() + 10000; alive() && Date.now() < end; ) await sleep(100);
    const left = alive();
    if (left) process.kill(pid);
    assert.equal(left, false);
  });

  it("takes no part without a secret, and says so when the hub does not know it", async () => {
    assert.deepEqual(await hook("").done, { code: 0, out: "", err: "" });
    const wrong = await hook("0".repeat(64)).done;
    assert.equal(wrong.code, 1);
    assert.match(wrong.err, /does not know the secret/);
    assert.equal((await hook("not one").done).code, 1);
  });

  it("wakes the orchestrator when the person asks it to hand over, and the next one with its report", async () => {
    const role = async () => (await server.get("/hub", session)).json;
    const put = (pathname, body) => request(server.port, { method: "PUT", pathname, body, headers: session });
    const { orchestrator: before, term } = await role();
    assert.equal((await put("/hub/orchestrator", { participant: "boss", if_term: term })).status, 200);
    await server.get("/hub/me", bearer(secrets.boss)); // it knows of that
    const boss = hook(secrets.boss);
    await listening(true, "boss");
    assert.equal((await put("/hub/handover", { participant: "worker", if_term: term + 1 })).status, 200);
    const woken = await boss.done;
    assert.equal(woken.code, 2);
    assert.match(woken.err, /your role in the hub\. Look with the tool hub_me/);
    const mine = (await server.get("/hub/me", bearer(secrets.boss))).json;
    assert.equal(mine.handover.to, "worker");
    const next = hook(secrets.worker);
    await listening();
    const given = await server.post("/hub/handover", { term: mine.term, report: "all quiet", private: false }, bearer(secrets.boss));
    assert.equal(given.status, 200, given.text);
    const told = await next.done;
    assert.equal(told.code, 2);
    assert.match(told.err, /unread messages? for you, from: boss/);
    const after = await role();
    assert.deepEqual([after.orchestrator, after.term, after.handover], ["worker", term + 2, null]);
    const inbox = (await server.get("/hub/messages", bearer(secrets.worker))).json;
    assert.equal(inbox.messages.at(-1).kind, "handover");
    await server.post("/hub/messages/ack", { seqs: inbox.messages.map((m) => m.seq) }, bearer(secrets.worker));
    await put("/hub/orchestrator", { participant: before, if_term: after.term });
    for (const id of ["boss", "worker"]) await server.get("/hub/me", bearer(secrets[id]));
  });

  it("tells the hub when a turn ended at the limit, and when one worked again", async () => {
    const state = async () => (await server.get("/hub/accounts", session)).json.accounts.find((a) => a.participants[0].id === "worker").state;
    const failed = hook(secrets.worker, "StopFailure", ["hub-wait"], { error: "rate_limit" });
    const becomes = async (wanted) => {
      for (const end = Date.now() + 10000; Date.now() < end && (await state()) !== wanted; ) await sleep(50);
      assert.equal(await state(), wanted);
    };
    await becomes("full");
    // Another error says nothing about the limit.
    const other = hook(secrets.worker, "StopFailure", ["hub-wait"], { error: "server_error" });
    assert.equal((await failed.done).code, 0);
    assert.equal(await state(), "full");
    const worked = hook(secrets.worker);
    assert.equal((await other.done).code, 0);
    await becomes("unknown");
    worked.child.kill();
  });

  it("hub-limits shows the limits as a status line and tells the hub, nothing else of the session", async () => {
    const at = Math.floor(Date.now() / 1000) + 3600;
    const status = { cwd: "/secret/place", rate_limits: { five_hour: { used_percentage: 23.5, resets_at: at }, seven_day: { used_percentage: 41.2, resets_at: at } } };
    assert.deepEqual(await hook(secrets.worker, undefined, ["hub-limits"], status).done, { code: 0, out: "5h 23% | 7d 41%\n".replace("\n", os.EOL), err: "" });
    const { accounts } = (await server.get("/hub/accounts", session)).json;
    assert.equal(accounts.find((a) => a.participants[0].id === "worker").used_percentage, 41.2);
    assert.equal((await hook(secrets.worker, undefined, ["hub-limits", "--quiet"], status).done).out, "");
    // Without limits, without a secret, with a wrong one: still a status line that works.
    assert.deepEqual(await hook(secrets.worker, undefined, ["hub-limits"]).done, { code: 0, out: "", err: "" });
    assert.equal((await hook("", undefined, ["hub-limits"], status).done).code, 0);
    // Nothing on stdin (NUL on Windows, a character device as a console is) is no terminal.
    assert.equal(spawnSync(binaryPath(), ["hub-limits"], { stdio: "ignore" }).status, 0);
    assert.equal((await hook("0".repeat(64), undefined, ["hub-limits"], status).done).code, 0);
  });

  it("prints a status line that PowerShell runs too", { skip: process.platform !== "win32" && "only Windows runs it with PowerShell" }, async () => {
    const { out } = await hook("", undefined, ["hub-limits", "--settings"]).done;
    // A path that needs quotes is run with the `& ` that docs/HUB.md names.
    const needsQuotes = /[^A-Za-z0-9\\/:._-]/.test(path.resolve(binaryPath()));
    const command = (needsQuotes ? "& " : "") + JSON.parse(out).statusLine.command;
    const input = JSON.stringify({ rate_limits: { five_hour: { used_percentage: 23.5, resets_at: Math.floor(Date.now() / 1000) + 3600 } } });
    const env = { ...process.env, AI_DESKTOP_CONFIG_DIR: dir, AI_DESKTOP_HUB_SECRET: "" };
    const ran = spawnSync("powershell", ["-NoProfile", "-Command", command], { env, input, encoding: "utf8" });
    assert.equal(ran.stdout.trim(), "5h 23%", ran.stderr);
  });

  it("does not wake the session for a wrong argument: that would never end", async () => {
    const { code, err } = await hook(secrets.worker, "Stop", ["hub-wait", "--setings"]).done;
    assert.equal(code, 1);
    assert.match(err, /--setings/);
  });

  it("prints hooks that start this program, without a secret", async () => {
    const { code, out } = await hook(secrets.worker, "Stop", ["hub-wait", "--settings"]).done;
    assert.equal(code, 0);
    assert.equal(path.basename(JSON.parse(out).hooks.Stop[0].hooks[0].command), path.basename(binaryPath()));
    assert.ok(!out.includes(secrets.worker));
  });
});
