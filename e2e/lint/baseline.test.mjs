// The CSS of the dashboard (ui/src) against its browser target: Biome's useBaseline (`biome.jsonc` in the repository root)
// checks every feature; this file runs it, keeps its target equal to `.mwgrc`, and shows that the rule does find a
// feature outside the target (a lint that checks nothing would pass as well). Plain Node: it starts Biome.
//
//   pnpm lint:css        (in e2e/)

import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { mkdirSync, mkdtempSync, readdirSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { createRequire } from 'node:module';
import { tmpdir } from 'node:os';
import { dirname, join } from 'node:path';
import { test } from 'node:test';
import { fileURLToPath } from 'node:url';

const e2e = join(dirname(fileURLToPath(import.meta.url)), '..');
const root = join(e2e, '..');
const config = readFileSync(join(root, 'biome.jsonc'), 'utf8');
const biome = createRequire(join(e2e, 'package.json')).resolve('@biomejs/biome/bin/biome');

/** Runs `biome lint` with `cwd` as the project folder, so the configuration found there decides the files. */
function lint(cwd) {
  return spawnSync(process.execPath, [biome, 'lint', '--reporter=json'], { cwd, encoding: 'utf8' });
}

test('biome.jsonc checks against the target of .mwgrc', () => {
  const target = JSON.parse(readFileSync(join(root, '.mwgrc'), 'utf8')).baseline;
  assert.equal(target, 'widely');
  assert.deepEqual(
    [...config.matchAll(/"available":\s*"([^"]+)"/g)].map((m) => m[1]),
    [target],
  );
});

/** The <style> blocks of the components below ui/src, as files Biome reads (it passes over those of a .svelte file). */
function writeStyles(dir) {
  const src = join(root, 'ui', 'src');
  let count = 0;
  for (const name of readdirSync(src, { recursive: true })) {
    if (!/\.(css|svelte)$/.test(name)) continue;
    const text = readFileSync(join(src, name), 'utf8');
    const css = name.endsWith('.css') ? text : (text.match(/<style>([\s\S]*?)<\/style>/)?.[1] ?? '');
    if (!css) continue;
    writeFileSync(join(dir, 'ui', 'src', `${name.replace(/[\\/]/g, '-')}.css`), css);
    count += 1;
  }
  return count;
}

/** A project folder of its own with the configuration of this one and an empty ui/src. */
function project(t) {
  const dir = mkdtempSync(join(tmpdir(), 'ai-desktop-baseline-'));
  t.after(() => rmSync(dir, { recursive: true, force: true }));
  mkdirSync(join(dir, 'ui', 'src'), { recursive: true });
  writeFileSync(join(dir, 'biome.jsonc'), config);
  return dir;
}

test('every style of the dashboard is within the target', (t) => {
  const dir = project(t);
  const count = writeStyles(dir);
  const run = lint(dir);
  const report = JSON.parse(run.stdout);
  assert.deepEqual(
    report.diagnostics.map((d) => `${d.location.path} ${d.message}`),
    [],
  );
  assert.equal(run.status, 0, run.stderr);
  // The walk reads the styles: a configuration that matches no file would be green as well.
  assert.ok(count > 10, `${count} styles`);
  assert.ok(report.summary.changed + report.summary.unchanged >= count, JSON.stringify(report.summary));
});

test('useBaseline finds what is outside the target, not what stands inside @supports', (t) => {
  const dir = project(t);
  writeFileSync(
    join(dir, 'ui', 'src', 'probe.css'),
    'a { backdrop-filter: blur(4px); }\n@supports (resize: both) { a { resize: both; } }\n',
  );
  const run = lint(dir);
  assert.equal(run.status, 1, `a feature outside the target makes the step red: ${run.stderr}`);
  const found = JSON.parse(run.stdout).diagnostics.map((d) => `${d.category} ${d.message}`);
  assert.deepEqual(found, ["lint/suspicious/useBaseline CSS property backdrop-filter isn't part of the chosen Baseline."]);
});
