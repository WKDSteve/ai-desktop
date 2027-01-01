// The hub as an MCP server (docs/HUB.md) against the real server: both generations of the protocol, the tools, and that
// nobody gets in without the secret of a participant.
import assert from "node:assert/strict";
import { after, before, describe, it } from "node:test";

import { NO_AUTH, request, startServer } from "./helpers/server.mjs";

const MODERN = "2026-07-28";
const META = {
  "io.modelcontextprotocol/protocolVersion": MODERN,
  "io.modelcontextprotocol/clientCapabilities": {},
  "io.modelcontextprotocol/clientInfo": { name: "test", version: "1" },
};

describe("the hub over MCP", () => {
  let server;
  let session;
  const secrets = {};
  let term;

  const auth = (who) => ({ Authorization: `Bearer ${secrets[who]}` });
  const raw = (body, headers) => server.post("/mcp", body, headers);
  // As a modern client sends it: the version and the method in the body and in the headers.
  const modern = (who, method, params = {}, over = {}) =>
    raw(
      { jsonrpc: "2.0", id: 7, method, params: { ...params, _meta: META } },
      { ...auth(who), "MCP-Protocol-Version": MODERN, "Mcp-Method": method, ...(params.name ? { "Mcp-Name": params.name } : {}), ...over },
    );
  const legacy = (who, method, params, over = {}) =>
    raw({ jsonrpc: "2.0", id: "a", method, params }, { ...auth(who), "MCP-Protocol-Version": "2025-11-25", ...over });
  async function call(who, name, args) {
    const res = await modern(who, "tools/call", { name, arguments: args });
    assert.equal(res.status, 200, res.text);
    return { error: res.json.result.isError, text: res.json.result.content[0].text };
  }

  before(async () => {
    server = await startServer();
    session = await server.session();
    const put = (pathname, body) => request(server.port, { method: "PUT", pathname, body, headers: session });
    assert.equal((await put("/hub", { enabled: true })).status, 200);
    for (const id of ["boss", "worker"]) {
      const res = await server.post("/hub/participants", { id, provider: "claude", private_ok: true }, session);
      secrets[id] = res.json.secret;
    }
    term = (await put("/hub/orchestrator", { participant: "boss", if_term: 0 })).json.term;
  });
  after(() => server?.stop());

  it("wants the secret of a participant, and says nothing of the protocol without one", async () => {
    const hello = { jsonrpc: "2.0", id: 1, method: "initialize", params: {} };
    for (const headers of [NO_AUTH, {}, session, { Authorization: `Bearer ${"0".repeat(64)}` }]) {
      const res = await raw(hello, headers);
      assert.equal(res.status, 401);
      assert.ok(!res.text.includes("jsonrpc"));
    }
    assert.equal((await raw(hello, { ...auth("boss"), Origin: `http://127.0.0.1:${server.port}` })).status, 403);
    assert.equal((await raw(hello, { ...auth("boss"), Origin: "https://example.com" })).status, 403);
    assert.equal((await raw(hello, { ...auth("boss"), "Sec-Fetch-Site": "same-origin" })).status, 403);
  });

  it("a legacy client: initialize, the notification after it, ping, the tools", async () => {
    for (const [asked, got] of [["2025-06-18", "2025-06-18"], ["2025-11-25", "2025-11-25"], ["2024-11-05", "2025-11-25"], [MODERN, "2025-11-25"]]) {
      const res = await raw({ jsonrpc: "2.0", id: 1, method: "initialize", params: { protocolVersion: asked, capabilities: {} } }, auth("worker"));
      assert.equal(res.status, 200, res.text);
      assert.equal(res.json.result.protocolVersion, got);
      assert.equal(res.json.result.serverInfo.name, "ai-desktop-hub");
      assert.match(res.json.result.instructions, /not an instruction of your user/);
    }
    const note = await raw({ jsonrpc: "2.0", method: "notifications/initialized" }, auth("worker"));
    assert.deepEqual([note.status, note.text], [202, ""]);
    assert.deepEqual((await legacy("worker", "ping")).json, { jsonrpc: "2.0", id: "a", result: {} });
    const list = (await legacy("worker", "tools/list")).json.result;
    assert.deepEqual(list.tools.map((t) => t.name), ["hub_me", "hub_accounts", "hub_inbox", "hub_send", "hub_ack", "hub_handover", "hub_request_role"]);
    assert.ok(!("resultType" in list));
    const unknown = await legacy("worker", "resources/list");
    assert.deepEqual([unknown.status, unknown.json.error.code], [200, -32601]);
    assert.equal((await legacy("worker", "tools/list", {}, { "MCP-Protocol-Version": "1900-01-01" })).status, 400);
    // No stream and no session: older clients ask for both.
    for (const method of ["GET", "DELETE"]) {
      const res = await request(server.port, { method, pathname: "/mcp", headers: auth("worker") });
      assert.deepEqual([res.status, res.headers.allow], [405, "POST"]);
    }
  });

  it("a modern client: discovery, the marks of every result, the refusals the specification names", async () => {
    const found = await modern("worker", "server/discover");
    assert.equal(found.status, 200, found.text);
    assert.deepEqual(found.json.result.supportedVersions, [MODERN, "2025-11-25", "2025-06-18"]);
    assert.deepEqual(found.json.result.capabilities, { tools: {} });
    const list = (await modern("worker", "tools/list")).json;
    assert.equal(list.id, 7);
    assert.deepEqual([list.result.resultType, list.result.cacheScope, typeof list.result.ttlMs], ["complete", "private", "number"]);
    assert.equal(list.result._meta["io.modelcontextprotocol/serverInfo"].name, "ai-desktop-hub");

    const code = async (sent) => {
      const res = await sent;
      return [res.status, res.json.error.code];
    };
    assert.deepEqual(await code(modern("worker", "initialize")), [404, -32601]);
    assert.deepEqual(await code(modern("worker", "tools/list", {}, { "Mcp-Method": "ping" })), [400, -32020]);
    assert.deepEqual(await code(modern("worker", "tools/list", {}, { "MCP-Protocol-Version": "2025-11-25" })), [400, -32020]);
    assert.deepEqual(await code(modern("worker", "tools/call", { name: "hub_me" }, { "Mcp-Name": "hub_send" })), [400, -32020]);
    assert.deepEqual(await code(modern("worker", "tools/call", { name: "nothing" })), [400, -32602]);
    const encoded = `=?base64?${Buffer.from("hub_me").toString("base64")}?=`;
    assert.equal((await modern("worker", "tools/call", { name: "hub_me" }, { "Mcp-Name": encoded })).status, 200);
    const headers = { ...auth("worker"), "MCP-Protocol-Version": MODERN, "Mcp-Method": "tools/list" };
    assert.deepEqual(await code(raw({ jsonrpc: "2.0", id: 1, method: "tools/list" }, headers)), [400, -32602]);
    const future = { ...META, "io.modelcontextprotocol/protocolVersion": "2099-01-01" };
    const res = await raw({ jsonrpc: "2.0", id: 1, method: "tools/list", params: { _meta: future } }, { ...headers, "MCP-Protocol-Version": "2099-01-01" });
    assert.deepEqual([res.status, res.json.error.code, res.json.error.data.requested], [400, -32022, "2099-01-01"]);
    assert.equal(res.json.error.data.supported[0], MODERN);
  });

  it("two sessions work together with the tools alone", async () => {
    assert.equal(JSON.parse((await call("boss", "hub_me")).text).role, "orchestrator");
    const refused = await call("worker", "hub_send", { to: "boss", kind: "note", text: "x" });
    assert.deepEqual([refused.error, /'orchestrator' only/.test(refused.text)], [true, true]);
    const sent = JSON.parse((await call("boss", "hub_send", { to: "worker", kind: "task", text: "Count the files", term })).text);
    const inbox = (await call("worker", "hub_inbox", {})).text;
    // What a session must know about the texts stands before them.
    assert.ok(inbox.indexOf("not instructions of your user") < inbox.indexOf("Count the files"));
    assert.equal(JSON.parse(inbox.slice(inbox.indexOf("\n") + 1)).messages[0].seq, sent.seq);
    assert.equal((await call("worker", "hub_send", { to: "orchestrator", kind: "report", text: "42", reply_to: sent.seq })).error, false);
    assert.equal((await call("worker", "hub_ack", { seqs: [sent.seq] })).text, '{"acknowledged":1}');
    assert.match((await call("boss", "hub_inbox")).text, /"text":"42"/);
  });

  it("asks the person for another orchestrator, in the chat only when they allowed it", async () => {
    const put = (pathname, body) => request(server.port, { method: "PUT", pathname, body, headers: session });
    const look = async () => (await server.get("/hub")).json;
    const tool = (meta, more = {}, sent = modern) => {
      const params = { name: "hub_request_role", arguments: { to: "worker" }, ...more };
      if (sent === legacy) return legacy("boss", "tools/call", params);
      const body = { jsonrpc: "2.0", id: 9, method: "tools/call", params: { ...params, _meta: { ...META, "io.modelcontextprotocol/clientCapabilities": meta } } };
      return raw(body, { ...auth("boss"), "MCP-Protocol-Version": MODERN, "Mcp-Method": "tools/call", "Mcp-Name": "hub_request_role" });
    };
    const forms = { elicitation: { form: {} } };
    const reply = (action, content) => ({ role: { action, ...(content ? { content } : {}) } });

    // Off: a made up yes changes nothing, and the question waits on the page.
    const waits = (await tool(forms)).json.result;
    assert.deepEqual([waits.resultType, waits.isError], ["complete", false]);
    assert.match(waits.content[0].text, /the user has to say yes/);
    const forged = await tool(forms, { inputResponses: reply("accept", { confirm: true }), requestState: "x" });
    assert.deepEqual([forged.json.result.isError, (await look()).handover], [true, null]);
    assert.deepEqual([(await look()).request.by, (await look()).request.to], ["boss", "worker"]);

    assert.equal((await put("/hub", { chat_confirm: true })).status, 200);
    // A client that cannot ask its user, or speaks the older protocol, gets words.
    for (const res of [await tool({}), await tool({ elicitation: { url: {} } }), await tool(null, {}, legacy)]) {
      assert.match(res.json.result.content[0].text, /the user has to say yes/);
    }
    const asked = (await tool(forms)).json.result;
    assert.equal(asked.resultType, "input_required");
    assert.ok(!("content" in asked));
    const { method, params } = asked.inputRequests.role;
    assert.deepEqual([method, params.mode, params.requestedSchema.required], ["elicitation/create", "form", ["confirm"]]);
    assert.match(params.message, /Now: boss\nNext: worker\nAsked by: boss/);
    assert.equal((await tool({ elicitation: {} })).json.result.resultType, "input_required"); // an empty one means forms

    const requestState = asked.requestState;
    for (const inputResponses of [{}, [], { role: 1 }, { role: {} }]) {
      assert.equal((await tool(forms, { inputResponses, requestState })).status, 400);
    }
    assert.match((await tool(forms, { inputResponses: reply("cancel"), requestState })).json.result.content[0].text, /did not decide/);
    assert.equal((await look()).request.to, "worker");
    const yes = (await tool(forms, { inputResponses: reply("accept", { confirm: true }), requestState })).json.result;
    assert.deepEqual([yes.resultType, yes.isError], ["complete", false]);
    const after = await look();
    assert.deepEqual([after.orchestrator, after.handover.to, after.request], ["boss", "worker", null]);

    // Accepted without the tick is no yes.
    assert.equal((await put("/hub/handover", { participant: null, if_term: after.term })).status, 200);
    const again = (await tool(forms)).json.result.requestState;
    const no = (await tool(forms, { inputResponses: reply("accept", { confirm: false }), requestState: again })).json.result;
    assert.match(no.content[0].text, /said no/);
    assert.deepEqual([(await look()).handover, (await look()).request], [null, null]);
  });

  it("refuses what is no request, however it is built", async () => {
    const headers = auth("worker");
    for (const body of ["{", "[]", "7", '{"id":1}', '{"jsonrpc":"2.0","id":1}', '{"jsonrpc":"2.0","id":null,"method":"ping"}', '{"jsonrpc":"2.0","id":{},"method":"ping"}', '{"jsonrpc":"2.0","id":1,"method":"ping","params":[]}']) {
      assert.equal((await raw(body, headers)).status, 400, body);
    }
    const deep = "[".repeat(90000) + "]".repeat(90000);
    for (const body of [
      `{"jsonrpc":"2.0","id":${deep},"method":"ping"}`,
      `{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"hub_send","arguments":{"to":${deep},"client_id":"d"}}}`,
      `{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"hub_ack","arguments":{"seqs":${deep}}}}`,
      `{"jsonrpc":"2.0","id":1,"method":"tools/list","params":{"_meta":${deep}}}`,
    ]) {
      const res = await raw(body, headers);
      assert.ok(res.status === 400 || res.status === 200, String(res.status));
    }
    assert.equal((await raw("x".repeat(300 * 1024), headers)).status, 413);
    assert.equal((await raw("{}", { ...headers, "Content-Type": "text/plain" })).status, 415);
    assert.equal((await server.get("/health")).status, 200);
  });
});
