// Is dashboard/, as it is checked in, exactly what the sources here build? Builds into it and compares with what was
// there before; exit 1 names the files that differ (and leaves the new build in place, to be committed).
//
//   pnpm build:check
import { readdirSync, readFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { build } from 'vite';

const ui = dirname(fileURLToPath(import.meta.url));
const out = join(ui, '..', 'dashboard');
const read = () => new Map(readdirSync(out).map((name) => [name, readFileSync(join(out, name), 'utf8')]));

const before = read();
await build({ root: ui, logLevel: 'warn' });
const after = read();
const differ = [...new Set([...before.keys(), ...after.keys()])].filter((name) => before.get(name) !== after.get(name));
if (after.size === 0 || differ.length > 0) {
  console.error(`dashboard/ is not what ui/ builds: ${differ.join(', ') || 'no file'}. Run "pnpm install && pnpm build" in ui/ and commit dashboard/.`);
  process.exit(1);
}
console.log(`dashboard/ is the build of ui/ (${[...after.keys()].join(', ')})`);
