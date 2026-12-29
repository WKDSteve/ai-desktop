// A started server says nothing that did not happen: until a job or a scheduled run changes there is no event. (Up to
// 2026-12-29 a placeholder agent told a made-up story at every start, the first line after 1 s, and asked a question
// whose answer did nothing; POST /decision took that answer.)
import assert from "node:assert/strict";
import { test } from "node:test";
import { setTimeout as sleep } from "node:timers/promises";

import { startServer } from "./helpers/server.mjs";

test("a server at rest has no event, and takes no answer to a question nobody asked", async () => {
  const server = await startServer();
  try {
    await sleep(2500);
    // push_event prints each event as "[<agent>] <message>"
    assert.doesNotMatch(server.output(), /^\[[^\]]+\] /m);
    assert.equal((await server.post("/decision", { id: "1", answer: "allow" })).status, 404);
  } finally {
    await server.stop();
  }
});
