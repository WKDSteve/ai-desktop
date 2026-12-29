// GET /events: every open page gets every event, not one of them each (src/event_bus.hpp).
import assert from "node:assert/strict";
import { test } from "node:test";
import { setTimeout as sleep } from "node:timers/promises";

import { startServer } from "./helpers/server.mjs";

/** Reads the stream like a page; `events` grows while it is open. */
async function open(server) {
  const abort = new AbortController();
  const res = await fetch(`http://127.0.0.1:${server.port}/events`, { headers: await server.session(), signal: abort.signal });
  assert.equal(res.status, 200);
  const events = [];
  const reading = (async () => {
    const decoder = new TextDecoder();
    let text = "";
    for await (const chunk of res.body) {
      text += decoder.decode(chunk, { stream: true });
      const lines = text.split("\n");
      text = lines.pop();
      for (const line of lines) if (line.startsWith("data: ")) events.push(JSON.parse(line.slice(6)));
    }
  })().catch(() => {});
  return { events, close: () => (abort.abort(), reading) };
}
async function until(what, ok) {
  for (let i = 0; i < 100; i++) {
    if (ok()) return;
    await sleep(100);
  }
  assert.fail(what());
}

test("two open pages both get every event, one that opens later only what comes after", async () => {
  const server = await startServer({ env: { AI_DESKTOP_JOBS_PER_MINUTE: "1000" } });
  const pages = [];
  const send = async () => {
    const res = await server.post("/jobs", {
      source: "tasks-desktop", task_id: "demo/one", title: "One", markdown: "text\n", area: "demo", vault: "E:/repos/tasks-vault", mode: "prefill",
    });
    assert.equal(res.status, 201, res.text);
    return res.json.job_id;
  };
  const jobsOf = (page) => page.events.filter((event) => event.type === "job").map((event) => event.message);
  try {
    pages.push(await open(server), await open(server));
    const ids = [];
    for (let i = 0; i < 4; i++) ids.push(await send());
    await until(() => JSON.stringify(pages.map(jobsOf)), () => pages.every((page) => jobsOf(page).length >= ids.length));
    for (const page of pages) assert.deepEqual(jobsOf(page), ids);

    await pages[1].close();
    const late = await open(server);
    pages.push(late);
    const last = await send();
    await until(() => JSON.stringify([jobsOf(pages[0]), jobsOf(late)]), () => jobsOf(pages[0]).includes(last) && jobsOf(late).includes(last));
    assert.deepEqual(jobsOf(late), [last]);
  } finally {
    await Promise.all(pages.map((page) => page.close()));
    await server.stop();
  }
});
