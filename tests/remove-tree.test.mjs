// The removal of a test's folder (helpers/remove-tree.mjs) waits for a program in it that is just ending.
import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { copyFileSync, existsSync, mkdtempSync } from "node:fs";
import os from "node:os";
import path from "node:path";
import { it } from "node:test";

import { removeTree } from "./helpers/remove-tree.mjs";
import { binaryPath } from "./helpers/server.mjs";

const exe = process.platform === "win32" ? ".exe" : "";
const fakeTasks = path.join(path.dirname(binaryPath()), `fake_tasks${exe}`);

it("a folder is removed although a program in it still runs for a moment", { skip: !existsSync(fakeTasks) && "build the test doubles first" }, async () => {
  const dir = mkdtempSync(path.join(os.tmpdir(), "ai-desktop-remove-"));
  const program = path.join(dir, `tasks${exe}`);
  copyFileSync(fakeTasks, program);
  const child = spawn(program, ["sleep", "1500"], { stdio: "ignore" });
  const ended = new Promise((resolve) => child.once("exit", resolve));
  await new Promise((resolve, reject) => child.once("spawn", resolve).once("error", reject));
  await removeTree(dir);
  assert.ok(!existsSync(dir));
  await ended;
});
