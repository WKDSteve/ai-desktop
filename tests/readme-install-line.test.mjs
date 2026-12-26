// The way the READMEs tell a person to install on Windows: the setup and SHA256SUMS downloaded in the browser (so they
// keep the mark of the internet), the setup checked with Get-FileHash, then started by hand (appkit release-kit README,
// "How a person installs on Windows"). No README names a line that pipes a download into Invoke-Expression or makes a
// script block of one: that goes around the mark and the execution policy, the pattern an EDR reads as an attack.
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import path from "node:path";
import { test } from "node:test";
import { repoRoot } from "./helpers/server.mjs";

const read = (rel) => readFileSync(path.join(repoRoot, rel), "utf8");

// The same pattern as PIPED_INSTALL_LINE of the release-kit's publish.sh, which warns on it.
const PIPED =
  /(?:^|[^\w-])(?:irm|iwr|Invoke-RestMethod|Invoke-WebRequest)\s[^\n]*\|\s*(?:iex|Invoke-Expression)(?![\w-])|\[scriptblock\]::Create\(\s*\(\s*(?:irm|iwr|Invoke-RestMethod|Invoke-WebRequest)(?![\w-])/i;

/** The Windows file of the rolling build, as rolling.yml publishes it. */
function rollingAsset() {
  const match = read(".github/workflows/rolling.yml").match(/^\s+windows-rolling-asset: (\S+)$/m);
  assert.ok(match, "rolling.yml: no windows-rolling-asset");
  return match[1];
}

test("the pattern finds the lines of before", () => {
  const url = "https://github.com/WKDSteve/ai-desktop/releases/download/latest/install.ps1";
  assert.match(`irm ${url} | iex`, PIPED);
  assert.match(`& ([scriptblock]::Create((irm ${url}))) -InstallArgs '/TASKS=desktopicon'`, PIPED);
  assert.doesNotMatch("a line that pipes a download into `Invoke-Expression`", PIPED);
});

for (const readme of ["README.md", "README.de.md"]) {
  test(`${readme} pipes no download into iex`, () => {
    const found = read(readme).split(/\r?\n/).filter((l) => PIPED.test(l));
    assert.deepEqual(found, []);
  });

  test(`${readme} checks the setup of the rolling build against SHA256SUMS`, () => {
    const text = read(readme);
    const asset = rollingAsset();
    assert.ok(text.includes(`$f = '${asset}'; if ((Get-Content .\\SHA256SUMS) -match`), `${readme}: no check line for ${asset}`);
    assert.ok(text.includes("releases/tag/latest"), `${readme}: no link to the rolling build`);
  });
}

test("the notes of the rolling build pipe no download into iex and check the setup", () => {
  const text = read(".github/rolling-notes.md");
  assert.deepEqual(text.split(/\r?\n/).filter((l) => PIPED.test(l)), []);
  assert.ok(text.includes(`$f = '${rollingAsset()}'; if ((Get-Content .\\SHA256SUMS) -match`), "no check line");
});
