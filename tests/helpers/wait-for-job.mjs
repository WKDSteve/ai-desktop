// Wait for a job by its progress, not by the clock. A hand-over starts some 25 git processes one after the other; on a
// machine at 100 % CPU that took 12 s and more (the push alone 4 s) without anything being stuck. So the limit is on
// silence: `quietMs` without a new status or new output. `maxMs` ends a job that talks for ever.
const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

// `read()` gives the job. Returns it as soon as `done(job)`, else as it was when a limit ran out: the caller's assert
// then shows its status and its output.
export async function waitForJob(read, done, { quietMs = 20000, maxMs = 180000, everyMs = 100 } = {}) {
  const start = Date.now();
  let seen;
  let changed = start;
  for (;;) {
    const job = await read();
    if (done(job)) return job;
    const now = Date.now();
    const state = JSON.stringify([job?.status, job?.output]);
    if (state !== seen) {
      seen = state;
      changed = now;
    }
    if (now - changed > quietMs || now - start > maxMs) return job;
    await sleep(everyMs);
  }
}
