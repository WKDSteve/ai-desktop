// The wait of the hand-over tests (tests/helpers/wait-for-job.mjs): slow is no failure, silent is one.
import assert from "node:assert/strict";
import { describe, it } from "node:test";

import { waitForJob } from "./helpers/wait-for-job.mjs";

const over = (job) => job.status !== "running";

// A job that says a new line at each of the first `lines` reads, and is done after them if `ends`.
function talking(lines, ends = true) {
  let n = 0;
  return async () => {
    n += 1;
    const said = Math.min(n, lines);
    return { status: ends && n > lines ? "done" : "running", output: "line\n".repeat(said) };
  };
}

describe("waitForJob", () => {
  it("waits for a job longer than the limit of silence, as long as it goes on", async () => {
    const start = Date.now();
    const job = await waitForJob(talking(12), over, { quietMs: 400, everyMs: 100 });
    assert.equal(job.status, "done");
    assert.ok(Date.now() - start > 1000, "longer than the 400 ms of silence it may have");
  });

  it("gives up on a silent job and hands over how it was left", async () => {
    const job = await waitForJob(talking(2, false), over, { quietMs: 300, everyMs: 20, maxMs: 60000 });
    assert.deepEqual(job, { status: "running", output: "line\nline\n" });
  });

  it("gives up on a job that talks for ever", async () => {
    const job = await waitForJob(talking(1e6), over, { quietMs: 60000, maxMs: 300, everyMs: 20 });
    assert.equal(job.status, "running");
  });
});
