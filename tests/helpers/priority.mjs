// The CPU priority of a test run: normal, even when the run was started lower.
//
// A heavy command of a session runs with BelowNormal (`testing ci commit`, the maintainer's low-priority starter), and
// every process below it inherits that: the test files, Chrome, the server and each program it starts. Under Windows a
// BelowNormal process gets no CPU at all while processes of normal priority fill every core, so every wait of a test can
// fail, however long (2026-12-22: a job that takes a second still ran after 15). `server.mjs` and the Playwright config
// raise their process back to normal before they start anything. As ui/e2e/priority.ts of testing-desktop.

import os from "node:os";

// Node's numbers: higher is lower, like a nice value; BelowNormal is 10, Idle 19 (os.constants.priority).
export const PRIORITY_NORMAL = os.constants.priority.PRIORITY_NORMAL;

// Raises this process to normal priority under Windows when it runs lower; a higher priority is kept, and other systems
// are left alone (raising a nice value back needs a privilege there). Returns the priority it found and the one it runs
// with now.
export function normalPriority(platform = process.platform, sys = os) {
  const found = sys.getPriority(0);
  if (platform !== "win32" || found <= PRIORITY_NORMAL) return { found, now: found };
  sys.setPriority(0, PRIORITY_NORMAL);
  return { found, now: sys.getPriority(0) };
}
