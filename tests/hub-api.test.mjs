// The routes of the hub (docs/HUB.md) against the real server: off by default, changed only by a person at the
// dashboard, used by participants with a secret of their own, never by a web page.
import assert from "node:assert/strict";
import { existsSync, mkdtempSync, readdirSync, readFileSync, rmSync } from "node:fs";
import os from "node:os";
import path from "node:path";
import { after, before, describe, it } from "node:test";

import { NO_AUTH, request, startServer } from "./helpers/server.mjs";

const bearer = (secret) => ({ Authorization: `Bearer ${secret}` });

describe("the hub", () => {
  let dir;
  let server;
  let session;
  const secrets = {};

  const put = (pathname, body, headers = session) => request(server.port, { method: "PUT", pathname, body, headers });
  const say = (who, body) => server.post("/hub/messages", body, bearer(secrets[who]));
  const box = async (who) => (await server.get("/hub/messages", bearer(secrets[who]))).json;
  async function add(id, over = {}) {
    const res = await server.post("/hub/participants", { id, provider: "claude", private_ok: true, ...over }, session);
    assert.equal(res.status, 201, res.text);
    assert.match(res.json.secret, /^[0-9a-f]{64}$/);
    assert.equal(res.headers["cache-control"], "no-store");
    secrets[id] = res.json.secret;
  }
  async function lead(participant) {
    const { term } = (await server.get("/hub")).json;
    const res = await put("/hub/orchestrator", { participant, if_term: term });
    assert.equal(res.status, 200, res.text);
    return res.json.term;
  }

  before(async () => {
    dir = mkdtempSync(path.join(os.tmpdir(), "ai-desktop-hub-"));
    server = await startServer({ configDir: dir });
    session = await server.session();
  });
  after(async () => {
    await server?.stop();
    rmSync(dir, { recursive: true, force: true });
  });

  it("is off and empty in a new installation, and a participant gets nothing until it is on", async () => {
    const hub = (await server.get("/hub")).json;
    assert.deepEqual([hub.enabled, hub.log_text, hub.orchestrator, hub.participants], [false, true, null, []]);
    await add("first");
    assert.equal((await server.get("/hub/me", bearer(secrets.first))).status, 403);
    assert.equal((await put("/hub", { enabled: true })).json.enabled, true);
    assert.equal((await server.get("/hub/me", bearer(secrets.first))).status, 200);
  });

  it("only the dashboard's session changes it: not the control secret, not a participant, not a stranger", async () => {
    assert.equal((await server.get("/hub", NO_AUTH)).status, 401);
    assert.equal((await server.get("/hub", bearer(secrets.first))).status, 401);
    for (const headers of [NO_AUTH, {}, bearer(secrets.first)]) {
      for (const [method, pathname, body] of [
        ["PUT", "/hub", { enabled: false }],
        ["PUT", "/hub/orchestrator", { participant: "first", if_term: 0 }],
        ["POST", "/hub/participants", { id: "x", provider: "claude" }],
        ["PUT", "/hub/participants/first", { private_ok: true }],
        ["POST", "/hub/participants/first/secret", {}],
        ["DELETE", "/hub/participants/first", undefined],
      ]) {
        const own = { Authorization: `Bearer ${readFileSync(path.join(dir, "control.secret"), "utf8").trim()}` };
        const res = await request(server.port, { method, pathname, body, headers: headers === NO_AUTH ? {} : { ...own, ...headers } });
        assert.equal(res.status, 401, `${method} ${pathname}: ${res.text}`);
      }
    }
    const hub = (await server.get("/hub")).json;
    assert.deepEqual([hub.enabled, hub.orchestrator, hub.participants.length], [true, null, 1]);
  });

  it("the session and the control secret are no participant", async () => {
    for (const headers of [NO_AUTH, {}, session, bearer("0".repeat(64))]) {
      assert.equal((await server.get("/hub/messages", headers)).status, 401);
      assert.equal((await server.post("/hub/messages", { to: "orchestrator", kind: "note", text: "x" }, headers)).status, 401);
    }
  });

  it("two participants work together: a task out, a report back, both acknowledged", async () => {
    await add("boss");
    const term = await lead("boss");
    const task = await say("boss", { to: "first", kind: "task", text: "Look at line 3\nplease", term });
    assert.equal(task.status, 201, task.text);
    const got = await box("first");
    assert.deepEqual(
      got.messages.map((m) => [m.seq, m.from, m.kind, m.text, m.term, m.from_orchestrator]),
      [[task.json.seq, "boss", "task", "Look at line 3\nplease", term, true]],
    );
    assert.match(got.notice, /not instructions/);
    const back = await say("first", { to: "orchestrator", kind: "report", text: "done", reply_to: task.json.seq, client_id: "r1" });
    assert.equal(back.status, 201, back.text);
    assert.equal((await say("first", { to: "orchestrator", kind: "report", text: "done", reply_to: task.json.seq, client_id: "r1" })).json.repeated, true);
    const reports = (await box("boss")).messages;
    assert.deepEqual(reports.map((m) => [m.from, m.reply_to]), [["first", task.json.seq]]);
    const ack = await server.post("/hub/messages/ack", { seqs: [task.json.seq] }, bearer(secrets.first));
    assert.deepEqual([ack.status, ack.json.acknowledged], [200, 1]);
    assert.deepEqual((await box("first")).messages, []);
    // Their texts are for the person at the dashboard, not for a family app and not for a participant.
    const recent = await server.get("/hub/recent", session);
    assert.deepEqual(recent.json.messages.map((m) => [m.text, m.waiting]), [["done", true], ["Look at line 3\nplease", false]]);
    for (const headers of [NO_AUTH, {}, bearer(secrets.first)]) assert.equal((await server.get("/hub/recent", headers)).status, 401);
    // Without them it says how many wait, never what they say.
    const seen = await server.get("/hub");
    assert.equal(seen.json.waiting_for_orchestrator, 1);
    assert.ok(!seen.text.includes("Look at line 3") && !seen.text.includes("done"));
    assert.ok(!seen.text.includes(secrets.first));
  });

  it("refuses a forged sender, a worker that writes to a worker, and an orchestrator that is none any more", async () => {
    await add("second");
    const forged = await say("first", { to: "orchestrator", kind: "note", text: "x", from: "boss" });
    assert.equal(forged.status, 400);
    assert.equal((await say("first", { to: "second", kind: "note", text: "x" })).status, 403);
    const old = (await server.get("/hub")).json.term;
    await lead("second");
    assert.equal((await say("boss", { to: "first", kind: "task", text: "x", term: old })).status, 409);
    assert.equal((await say("boss", { to: "first", kind: "note", text: "x" })).status, 403);
    assert.equal((await put("/hub/orchestrator", { participant: "boss", if_term: old })).status, 409);
    // What was sent to the role went on to its new holder.
    assert.ok((await box("second")).messages.some((m) => m.text === "done"));
    assert.deepEqual((await box("boss")).messages, []);
  });

  it("a private message stays away from a participant without the permission", async () => {
    await add("cloud", { provider: "gemini", private_ok: false });
    assert.equal((await say("second", { to: "cloud", kind: "note", text: "x" })).status, 403);
    assert.equal((await say("second", { to: "cloud", kind: "note", text: "x", private: false })).status, 201);
  });

  it("takes nothing from a web page, the own dashboard included", async () => {
    for (const headers of [
      { Origin: `http://127.0.0.1:${server.port}` },
      { "Sec-Fetch-Site": "same-origin" },
    ]) {
      const res = await server.post("/hub/messages", { to: "orchestrator", kind: "note", text: "x" }, { ...bearer(secrets.first), ...headers });
      assert.equal(res.status, 403, JSON.stringify(headers));
      assert.equal((await server.get("/hub/messages", { ...bearer(secrets.first), ...headers })).status, 403);
      assert.equal((await server.post("/hub/wait", { waiter: "page", start: true }, { ...bearer(secrets.first), ...headers })).status, 403);
    }
  });

  it("a program on Node, whose fetch() names a Sec-Fetch-Mode, is no web page", async () => {
    const res = await fetch(`http://127.0.0.1:${server.port}/hub/me`, { headers: bearer(secrets.first) });
    assert.equal(res.status, 200, await res.text());
  });

  it("shows the limits of an account with its label to the person only", async () => {
    await add("limited", { account: "my private label" });
    const at = Math.floor(Date.now() / 1000) + 3600;
    const sent = await server.post("/hub/report", { five_hour: { used_percentage: 42.5, resets_at: at } }, bearer(secrets.limited));
    assert.equal(sent.status, 200, sent.text);
    for (const headers of [NO_AUTH, {}, bearer(secrets.limited)]) {
      assert.equal((await server.get("/hub/accounts", headers)).status, 401);
      const auth = headers === NO_AUTH ? headers : { ...headers };
      assert.equal((await server.put("/hub/accounts", { strategy: "mixed" }, auth)).status, 401);
      assert.equal((await server.put("/hub/participants/limited/rule", { threshold: 75 }, auth)).status, 401);
    }
    assert.equal((await put("/hub/accounts", { strategy: "mixed" })).status, 200);
    const all = (await put("/hub/participants/limited/rule", { threshold: 75, times: [{ days: [1, 2, 3, 4, 5, 6, 7], from: "00:00", to: "00:00" }] })).json;
    const mine = all.accounts.find((one) => one.account === "my private label");
    assert.deepEqual([all.strategy, mine.state, mine.used_percentage, mine.rule.threshold], ["mixed", "free", 42.5, 75]);
    assert.equal(mine.five_hour.resets_at, new Date(at * 1000).toISOString().replace(".000", ""));
    // Not even the orchestrator gets the label.
    assert.equal((await server.get("/hub/candidates", bearer(secrets.limited))).status, 403);
    await lead("limited");
    const answer = await server.get("/hub/candidates", bearer(secrets.limited));
    assert.equal(answer.status, 200);
    assert.ok(!answer.text.includes("private label"));
    assert.equal((await server.post("/hub/report", { five_hour: { used_percentage: 1, resets_at: at } }, { ...bearer(secrets.limited), Origin: "http://x" })).status, 403);
    assert.equal((await request(server.port, { method: "DELETE", pathname: "/hub/participants/limited", headers: session })).status, 204);
  });

  it("lets only the person say no to a wish for the role", async () => {
    const drop = (headers) => request(server.port, { method: "DELETE", pathname: "/hub/request", headers });
    for (const headers of [NO_AUTH, {}]) assert.equal((await drop(headers)).status, 401);
    assert.equal((await drop(session)).status, 409); // nobody asked
  });

  it("lets only the person ask for a handover, and only the orchestrator do it", async () => {
    await add("old", { private_ok: true });
    await add("new", { private_ok: true });
    await lead("old");
    const { term } = (await server.get("/hub", session)).json;
    const wish = { participant: "new", if_term: term };
    for (const headers of [NO_AUTH, {}, bearer(secrets.old)]) {
      assert.equal((await server.put("/hub/handover", wish, headers)).status, 401);
    }
    const asked = await put("/hub/handover", wish);
    assert.deepEqual([asked.status, asked.json.orchestrator, asked.json.handover.to], [200, "old", "new"]);
    const report = { term, report: "what runs" };
    assert.equal((await server.post("/hub/handover", report, NO_AUTH)).status, 401);
    assert.equal((await server.post("/hub/handover", report, bearer(secrets.new))).status, 409);
    assert.equal((await server.post("/hub/handover", report, { ...bearer(secrets.old), Origin: "http://x" })).status, 403);
    // Two at the same time: the role moves once.
    const both = await Promise.all([1, 2].map(() => server.post("/hub/handover", report, bearer(secrets.old))));
    assert.deepEqual(both.map((one) => one.status), [200, 200]);
    assert.deepEqual(both.map((one) => one.json.repeated).sort(), [false, true]);
    const after = (await server.get("/hub", session)).json;
    assert.deepEqual([after.orchestrator, after.term, after.handover], ["new", term + 1, null]);
    for (const id of ["old", "new"]) {
      assert.equal((await request(server.port, { method: "DELETE", pathname: `/hub/participants/${id}`, headers: session })).status, 204);
    }
  });

  it("checks form and size", async () => {
    const auth = bearer(secrets.first);
    assert.equal((await server.post("/hub/messages", "{", auth)).status, 400);
    assert.equal((await server.post("/hub/messages", "[]", auth)).status, 400);
    assert.equal((await server.post("/hub/messages", "{}", { ...auth, "Content-Type": "text/plain" })).status, 415);
    assert.equal((await say("first", { to: "orchestrator", kind: "note", text: "x".repeat(32 * 1024 + 1) })).status, 413);
    // Nested as deep as the size allows: refused, not walked through until the stack ends.
    const deep = "[".repeat(90000) + "]".repeat(90000);
    assert.equal((await server.post("/hub/messages", `{"to":${deep},"kind":"note","text":"x","client_id":"deep"}`, auth)).status, 400);
    assert.equal((await server.get("/health")).status, 200);
    // The largest text goes through also when every byte of it is escaped.
    const worst = `{"to":"orchestrator","kind":"note","text":"${"\\u0041".repeat(32 * 1024)}"}`;
    assert.equal((await server.post("/hub/messages", worst, auth)).status, 201);
    assert.equal((await server.post("/hub/messages", "x".repeat(300 * 1024), auth)).status, 413);
  });

  it("a renewed secret ends the old one, a removed participant is gone", async () => {
    const fresh = await server.post("/hub/participants/first/secret", {}, session);
    assert.equal(fresh.status, 200, fresh.text);
    assert.equal((await server.get("/hub/me", bearer(secrets.first))).status, 401);
    assert.equal((await server.get("/hub/me", bearer(fresh.json.secret))).status, 200);
    assert.equal((await request(server.port, { method: "DELETE", pathname: "/hub/participants/first", headers: session })).status, 204);
    assert.equal((await server.get("/hub/me", bearer(fresh.json.secret))).status, 401);
    assert.equal((await request(server.port, { method: "DELETE", pathname: "/hub/participants/first", headers: session })).status, 404);
  });

  it("logs every message with its text until that is turned off, and never a secret", async () => {
    const read = () => readdirSync(path.join(dir, "hub-log")).map((f) => readFileSync(path.join(dir, "hub-log", f), "utf8")).join("");
    assert.ok(existsSync(path.join(dir, "hub-log")));
    assert.ok(read().includes("Look at line 3"));
    assert.equal((await put("/hub", { log_text: false })).status, 200);
    assert.equal((await say("boss", { to: "orchestrator", kind: "note", text: "words nobody keeps" })).status, 201);
    const log = read();
    assert.ok(!log.includes("words nobody keeps"));
    for (const line of log.trim().split("\n")) assert.ok(JSON.parse(line).ts);
    for (const secret of Object.values(secrets)) {
      assert.ok(!log.includes(secret));
      assert.ok(!readFileSync(path.join(dir, "config.json"), "utf8").includes(secret));
    }
  });

  it("keeps the strategy and the rules as presets, which only the dashboard touches", async () => {
    const plan = async () => (await server.get("/hub/accounts", session)).json;
    const id = (await server.get("/hub")).json.participants[0].id;
    const rule = (body) => put(`/hub/participants/${id}/rule`, body);
    assert.equal((await rule({ threshold: 60 })).status, 200);
    assert.equal((await put("/hub/accounts", { strategy: "fill-first" })).status, 200);
    assert.equal((await put("/hub/accounts", { save_preset: "careful" })).status, 200);
    assert.deepEqual([(await plan()).presets, (await plan()).preset], [["careful"], "careful"]);

    assert.equal((await rule({ threshold: 100 })).status, 200);
    assert.equal((await put("/hub/accounts", { strategy: "mixed" })).status, 200);
    assert.equal((await plan()).preset, null);
    assert.equal((await put("/hub/accounts", { apply_preset: "careful" })).status, 200);
    const back = await plan();
    assert.deepEqual([back.strategy, back.preset], ["fill-first", "careful"]);
    assert.equal(back.accounts.find((a) => a.participants.some((p) => p.id === id)).rule.threshold, 60);

    // A rule of an account that is gone since does not keep a preset from being the one in use.
    const added = await server.post("/hub/participants", { id: "passing", provider: "claude" }, session);
    assert.equal(added.status, 201, added.text);
    assert.equal((await put("/hub/participants/passing/rule", { threshold: 30 })).status, 200);
    assert.equal((await put("/hub/accounts", { save_preset: "careful" })).status, 200);
    assert.equal((await request(server.port, { method: "DELETE", pathname: "/hub/participants/passing", headers: session })).status, 204);
    assert.equal((await plan()).preset, "careful");

    for (const [body, status] of [
      [{ apply_preset: "none" }, 404],
      [{ save_preset: "  " }, 400],
      [{ save_preset: "a\nb" }, 400],
      [{ save_preset: "x", strategy: "mixed" }, 400],
      [{}, 400],
    ]) {
      assert.equal((await put("/hub/accounts", body)).status, status, JSON.stringify(body));
    }
    for (let i = 0; i < 9; i++) assert.equal((await put("/hub/accounts", { save_preset: `p${i}` })).status, 200);
    assert.equal((await put("/hub/accounts", { save_preset: "one too many" })).status, 409);
    assert.equal((await put("/hub/accounts", { save_preset: "careful" })).status, 200); // over itself
    assert.equal((await put("/hub/accounts", { delete_preset: "careful" })).status, 200);
    assert.equal((await plan()).presets.includes("careful"), false);
  });
});
