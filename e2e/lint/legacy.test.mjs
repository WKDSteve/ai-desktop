// The sources of the dashboard (ui/src) against the legacy patterns of the Modern Web Guidance (`modern-web-guidance legacy-scan`): a gate on
// new findings. One that is kept on purpose (the guide's `keepWhen`) stands in legacy-kept.json with its reason, as
// { rule, file, line, reason }; `line` is the text of the line, since numbers move. An entry whose finding is gone is
// red too, so the list never allows more than there is. Plain Node: it starts the scanner of e2e/package.json.
//
//   pnpm lint:legacy     (in e2e/)

import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { mkdtempSync, readdirSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { dirname, join } from 'node:path';
import { test } from 'node:test';
import { fileURLToPath } from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const root = join(here, '..', '..');
const scanner = join(here, '..', 'node_modules', 'modern-web-guidance', 'skills', 'modern-web-guidance', 'modern-web.mjs');

/** Scans `dir` (below `cwd`). A report without rules or files is a failure, never "nothing found". */
function scan(cwd, dir) {
  const run = spawnSync(process.execPath, [scanner, 'legacy-scan', dir, '--json'], {
    cwd,
    encoding: 'utf8',
    env: { ...process.env, DISABLE_TELEMETRY: '1' },
  });
  assert.equal(run.status, 0, run.stderr);
  const report = JSON.parse(run.stdout);
  assert.ok(report.activeRuleCount > 0, run.stdout);
  const found = report.guides.flatMap((guide) =>
    guide.rules.flatMap((rule) =>
      rule.findings.map((f) => ({ rule: rule.ruleId, file: f.file, line: f.lineContent.trim(), at: f.line })),
    ),
  );
  assert.equal(found.length, report.totalFindings, 'the form of the report changed');
  return { found, files: report.scannedFileCount };
}

const key = ({ rule, file, line }) => `${rule} ${file}: ${line}`;

/** What is found and not kept, and what is kept and no longer found; the same line twice needs two entries. */
function compare(found, kept) {
  const open = kept.map(key);
  const added = [];
  for (const finding of found) {
    const at = open.indexOf(key(finding));
    if (at < 0) added.push(`new, line ${finding.at}: ${key(finding)}`);
    else open.splice(at, 1);
  }
  return [...added, ...open.map((entry) => `kept, but gone: ${entry}`)];
}

test('the dashboard has no legacy pattern beyond legacy-kept.json', () => {
  const kept = JSON.parse(readFileSync(join(here, 'legacy-kept.json'), 'utf8'));
  for (const entry of kept) assert.ok(entry.reason, `no reason: ${key(entry)}`);
  const { found, files } = scan(root, 'ui/src');
  // Every file is read (the scanner leaves out tests and declarations): a wrong folder, or one the scanner passes over, would be green as well.
  assert.equal(files, readdirSync(join(root, 'ui/src'), { recursive: true }).filter((name) => /\.\w+$/.test(name) && !/\.(test|d)\.ts$/.test(name)).length);
  assert.deepEqual(compare(found, kept), []);
});

test('the scan finds a legacy pattern, and the comparison names it', (t) => {
  const dir = mkdtempSync(join(tmpdir(), 'ai-desktop-legacy-'));
  t.after(() => rmSync(dir, { recursive: true, force: true }));
  writeFileSync(join(dir, 'probe.js'), '\nconst sorted = [3, 1].slice().sort();\n');
  const { found } = scan(dir, '.');
  const line = 'js/copying-array-methods probe.js: const sorted = [3, 1].slice().sort();';
  assert.deepEqual(compare(found, []), [`new, line 2: ${line}`]);
  assert.deepEqual(compare(found, found), []);
  assert.deepEqual(compare([...found, ...found], found), [`new, line 2: ${line}`]);
  assert.deepEqual(compare([], found), [`kept, but gone: ${line}`]);
});
