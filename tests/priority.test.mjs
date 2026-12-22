// The CPU priority of a test run (helpers/priority.mjs): raised to normal under Windows, never lowered.
import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import os from "node:os";
import { describe, it } from "node:test";
import { fileURLToPath } from "node:url";

import { PRIORITY_NORMAL, normalPriority } from "./helpers/priority.mjs";

const { PRIORITY_BELOW_NORMAL, PRIORITY_LOW, PRIORITY_ABOVE_NORMAL } = os.constants.priority;

// A process of the given priority that records what is set.
function fake(start) {
  let now = start;
  const set = [];
  return {
    set,
    getPriority: () => now,
    setPriority: (pid, priority) => {
      assert.equal(pid, 0);
      set.push(priority);
      now = priority;
    },
  };
}

describe("the priority of a test run", () => {
  for (const start of [PRIORITY_BELOW_NORMAL, PRIORITY_LOW]) {
    it(`is raised from ${start} to normal under Windows`, () => {
      const sys = fake(start);
      assert.deepEqual(normalPriority("win32", sys), { found: start, now: PRIORITY_NORMAL });
      assert.deepEqual(sys.set, [PRIORITY_NORMAL]);
    });
  }

  for (const start of [PRIORITY_NORMAL, PRIORITY_ABOVE_NORMAL]) {
    it(`stays at ${start}, never lowered`, () => {
      const sys = fake(start);
      assert.deepEqual(normalPriority("win32", sys), { found: start, now: start });
      assert.deepEqual(sys.set, []);
    });
  }

  it("is left alone on other systems", () => {
    const sys = fake(PRIORITY_BELOW_NORMAL);
    assert.deepEqual(normalPriority("linux", sys), { found: PRIORITY_BELOW_NORMAL, now: PRIORITY_BELOW_NORMAL });
    assert.deepEqual(sys.set, []);
  });

  // A test file and the browser tests of a run that was started BelowNormal: what they start runs at normal priority.
  for (const file of ["./helpers/server.mjs", "../e2e/playwright.config.mjs"]) {
    it(`is raised by ${file} before it starts anything`, { skip: process.platform !== "win32" && "Windows only" }, (t) => {
      const url = new URL(file, import.meta.url);
      const child =
        "const os = require('node:os'); os.setPriority(0, os.constants.priority.PRIORITY_BELOW_NORMAL);" +
        `import(${JSON.stringify(url.href)}).then(() => console.log(require('node:child_process')` +
        ".execFileSync(process.execPath, ['-e', 'process.stdout.write(String(require(\"node:os\").getPriority(0)))'], { encoding: 'utf8' }).trim())," +
        " (e) => { console.log(e.code); });";
      const out = execFileSync(process.execPath, ["-e", child], { encoding: "utf8", cwd: fileURLToPath(new URL("..", import.meta.url)) }).trim();
      if (out === "ERR_MODULE_NOT_FOUND") return t.skip("the packages of e2e/ are not installed");
      assert.equal(Number(out), PRIORITY_NORMAL);
    });
  }
});
