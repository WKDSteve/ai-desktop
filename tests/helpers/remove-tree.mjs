// Removes the folder of a test. A program that was just ended keeps its file locked for a moment under Windows (a run ends
// the descendants of Claude Code with it, among them a `tasks` in the folder of the test): the removal is tried again
// until the file is free, up to about 20 s. Not rmSync: with the same options it gives up at once on such a file
// (EPERM, Node 26.2).
import { rm } from "node:fs/promises";

export function removeTree(dir) {
  return rm(dir, { recursive: true, force: true, maxRetries: 20, retryDelay: 100 });
}
