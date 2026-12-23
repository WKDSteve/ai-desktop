// The "Machines" tile of the dashboard reads `testing machines --json` (a stand-in here, the fixture of the schema
// testing-machines/1): the route passes on only what the tile shows, wants the login, and answers 404 without a
// testing command, so the dashboard shows no tile then.
import assert from "node:assert/strict";
import { copyFileSync, mkdtempSync, readFileSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import path from "node:path";
import { after, before, describe, it } from "node:test";

import { binaryPath, NO_AUTH, startServer } from "./helpers/server.mjs";

const exe = process.platform === "win32" ? ".exe" : "";
const fakeTasks = path.join(path.dirname(binaryPath()), `fake_tasks${exe}`);

const FIXTURE = {
  schema: "testing-machines/1",
  generated: "2026-12-23T19:00:00Z",
  machines: [
    {
      id: "box1", label: "box1", kind: "ssh", state: "online", checked: "2026-12-23T19:00:00Z",
      address: "192.0.2.10", user: "tester", mac: "02:00:00:00:00:01",
      load: { cpu_percent: 12, mem_free_mb: 4100 },
      current: { what: "ci commit", repo: "x.nvim", sha: "0123abcd", since: "2026-12-23T18:58:00Z" },
      stats: { runs_7d: 12, busy_s_7d: 4200, green_7d: 11 },
    },
    { id: "box2", label: "box2\u202e<script>", state: "asleep" },
    { id: "box3", state: "something new" },
  ],
};

describe("GET /machines", () => {
  let root;
  let server;
  before(async () => {
    root = mkdtempSync(path.join(tmpdir(), "ai-desktop-machines-"));
    const fixture = path.join(root, "machines.json");
    writeFileSync(fixture, JSON.stringify(FIXTURE));
    const testing = path.join(root, `testing${exe}`);
    copyFileSync(fakeTasks, testing);
    server = await startServer({
      env: {
        AI_DESKTOP_TESTING_CLI: testing,
        FAKE_TESTING_MACHINES: fixture,
        FAKE_TESTING_LOG: path.join(root, "testing.log"),
      },
    });
  });
  after(async () => {
    await server?.stop();
  });

  it("passes on the tile's fields only, cleaned", async () => {
    const res = await server.get("/machines");
    assert.equal(res.status, 200, res.text);
    const [one, two, three] = res.json.machines;
    assert.deepEqual(one, {
      id: "box1", label: "box1", state: "online", checked: "2026-12-23T19:00:00Z",
      current: { what: "ci commit", repo: "x.nvim", since: "2026-12-23T18:58:00Z" },
      stats: { runs_7d: 12, busy_s_7d: 4200, green_7d: 11 },
    });
    assert.equal(two.label, "box2script", "no bidi mark, no markup");
    assert.equal(two.state, "asleep");
    assert.equal(three.state, "unknown", "an unknown state is unknown");
    for (const word of ["192.0.2.10", "tester", "02:00:00"]) assert.ok(!res.text.includes(word), word);
  });

  it("asks only for the list: no wake argument, one call within the cache time", async () => {
    await server.get("/machines");
    await server.get("/machines");
    const calls = readFileSync(path.join(root, "testing.log"), "utf8").trim().split("\n").map((l) => JSON.parse(l).args);
    assert.ok(calls.length >= 1);
    for (const args of calls) assert.deepEqual(args, ["machines", "--json"]);
    assert.equal(calls.length, 1, "kept for a few seconds");
  });

  it("wants the login", async () => {
    const res = await server.get("/machines", NO_AUTH);
    assert.equal(res.status, 401);
  });
});

describe("GET /machines without testing.nvim or with a broken answer", () => {
  it("is 404 without a testing command and 502 for a document of another schema", async () => {
    const none = await startServer({ env: { AI_DESKTOP_TESTING_CLI: path.join(tmpdir(), "no-such-testing-command") } });
    try {
      assert.equal((await none.get("/machines")).status, 404);
    } finally {
      await none.stop();
    }
    const root = mkdtempSync(path.join(tmpdir(), "ai-desktop-machines-bad-"));
    const bad = path.join(root, "bad.json");
    writeFileSync(bad, JSON.stringify({ schema: "testing-machines/9", machines: [] }));
    const testing = path.join(root, `testing${exe}`);
    copyFileSync(fakeTasks, testing);
    const server = await startServer({ env: { AI_DESKTOP_TESTING_CLI: testing, FAKE_TESTING_MACHINES: bad } });
    try {
      assert.equal((await server.get("/machines")).status, 502);
    } finally {
      await server.stop();
    }
  });
});

describe("GET /machines when the command fails", () => {
  it("keeps the failure as long as an answer: one start for two requests", async () => {
    const root = mkdtempSync(path.join(tmpdir(), "ai-desktop-machines-fail-"));
    const testing = path.join(root, `testing${exe}`);
    copyFileSync(fakeTasks, testing);
    const log = path.join(root, "testing.log");
    const server = await startServer({
      env: {
        AI_DESKTOP_TESTING_CLI: testing,
        FAKE_TESTING_MACHINES: path.join(root, "none.json"),
        FAKE_TESTING_MACHINES_EXIT: "3",
        FAKE_TESTING_LOG: log,
      },
    });
    try {
      assert.equal((await server.get("/machines")).status, 502);
      assert.equal((await server.get("/machines")).status, 502);
      assert.equal(readFileSync(log, "utf8").trim().split("\n").length, 1, "the failure is kept, not asked again");
    } finally {
      await server.stop();
    }
  });
});
