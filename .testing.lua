-- .testing.lua -- what testing.nvim runs in this repository (docs/CI.md there, "Native apps"). ai-desktop has no Lua
-- spec; `testing sheets run --all --engine browser` runs its test sheets.
--
-- `ci`: the pipeline of `testing ci` / `testing ci commit` as process steps, so a commit is checked in a worktree of
-- its own and never in the checkout other sessions work in. `--quick` has no spec selection to make: `quick` is the
-- cheap part that reaches every diff (the Python checks of the job hygiene), `full` adds the build, ctest and the API
-- tests against the real binary (job native). `browser` is the Playwright and axe checks of the dashboard (job
-- dashboard, the Chrome of the machine, with the build it needs): not in `full`; run it by name
-- (`--profile=browser`).
--
-- The build is the one of scripts/setup.ps1 without its install, its launcher and its change of the user's PATH:
-- `vendor` fetches the two header-only dependencies into third_party/ (the list, the addresses and the SHA-256 come
-- from setup.ps1, so there is one list; a file that is there is checked, never overwritten), then CMake with MinGW
-- Makefiles and g++ of MSYS2 (C:\msys64\mingw64\bin on PATH, as setup.ps1 puts it). A worktree has no build/: the first
-- build of a run is a full one. cmake, g++ and node live on Windows, not in WSL2: start a quick run with `--no-wsl`.

-- On Windows pnpm is a shell script libuv cannot spawn, so the step starts the pnpm.cmd shim; elsewhere it is `pnpm`.
local pnpm = package.config:sub(1, 1) == "\\" and "pnpm.cmd" or "pnpm"

-- the MinGW-w64 of MSYS2 below MSYS2_ROOT (setup.ps1 -Msys2Root), else C:/msys64; CMake finds its OpenSSL only when
-- told, as setup.ps1 tells it. Not MINGW_PREFIX: Git Bash and the MSYS2 shells set it to /mingw64, a POSIX path that
-- Git Bash turns into the mingw64 of Git (another OpenSSL).
local mingw = ((os.getenv("MSYS2_ROOT") or "C:/msys64") .. "/mingw64"):gsub("\\", "/")

local vendor = table.concat({
  "import hashlib, pathlib, re, sys, urllib.request",
  "src = pathlib.Path('scripts/setup.ps1').read_text(encoding='utf-8')",
  "deps = re.findall(r\"Path\\s*=\\s*'([^']+)'\\s*Url\\s*=\\s*'([^']+)'\\s*Sha256\\s*=\\s*'([0-9a-f]{64})'\", src)",
  "if not deps: sys.exit('no vendored dependency found in scripts/setup.ps1')",
  "for path, url, sha in deps:",
  "    p = pathlib.Path(path.replace(chr(92), '/'))",
  "    if not p.exists():",
  "        p.parent.mkdir(parents=True, exist_ok=True)",
  "        data = urllib.request.urlopen(url, timeout=60).read()",
  "        if hashlib.sha256(data).hexdigest() != sha: sys.exit(f'{url}: SHA-256 differs from setup.ps1')",
  "        p.write_bytes(data)",
  "    if hashlib.sha256(p.read_bytes()).hexdigest() != sha: sys.exit(f'{p}: SHA-256 differs from setup.ps1')",
  "    print(f'{p}: ok')",
}, "\n")

-- `sheets`: what the browser sheets in TESTS/sheets run against (docs/SHEETS.md there): the binary of build/, which has
-- to be there, started by tests/helpers/sheet-server.mjs with a config folder of the run and a stand-in model. The
-- folder is the `tests` of this repository: one folder on Windows, where ai-desktop is built and the sheets run.
return {
  sheets = {
    browser = { playwright_dir = "e2e", channel = "chrome" },
    apps = {
      dashboard = {
        run = { "node", "tests/helpers/sheet-server.mjs", "${temp}" },
        ready = { stdout = "^http://127%.0%.0%.1:%d+/#job=", as = "link" },
      },
      ["dashboard-running-job"] = {
        run = { "node", "tests/helpers/sheet-server.mjs", "${temp}", "running" },
        ready = { stdout = "^http://127%.0%.0%.1:%d+/#job=", as = "link" },
      },
    },
  },
  ci = {
    default = "full",
    profiles = {
      quick = {
        "tools-test",
        "control-chars",
        "color-literals",
        "dashboard-size",
        "release-kit-pin",
        "install-runners",
        "lint-ps1-changed",
      },
      full = { "quick", "lint-ps1", "vendor", "configure", "build", "ctest", "api-test" },
      browser = {
        "ui-install",
        "ui-check",
        "ui-test",
        "ui-build",
        "vendor",
        "configure",
        "build",
        "e2e-install",
        "lint-css",
        "e2e",
      },
    },
    steps = {
      ["tools-test"] = {
        run = { "python", "-m", "unittest", "discover", "-s", "tools", "-p", "test_*.py" },
        timeout = "5m",
      },
      ["control-chars"] = { run = { "python", "tools/check-control-chars.py" }, timeout = "2m" },
      ["color-literals"] = {
        run = {
          "python",
          "tools/check-color-literals.py",
          "--root",
          "ui/src",
          "--tokens",
          "ui/src/palette.css",
        },
        timeout = "2m",
      },
      ["dashboard-size"] = { run = { "python", "tools/check-dashboard-size.py" }, timeout = "2m" },
      ["release-kit-pin"] = { run = { "python", "tools/check-release-kit-pin.py" }, timeout = "2m" },
      ["install-runners"] = { run = { "python", "tools/check-install-runners.py" }, timeout = "2m" },
      -- PSScriptAnalyzer as in the CI (one script, one version). It takes seconds, so quick runs it only when a .ps1 was
      -- changed. Without the module it skips itself; nothing is installed here.
      ["lint-ps1-changed"] = {
        run = { "scripts/lint-ps1.ps1", "-Changed" },
        when = { os = { "windows" } },
        skip_exit = 3,
        timeout = "3m",
      },
      ["lint-ps1"] = {
        run = { "scripts/lint-ps1.ps1" },
        when = { os = { "windows" } },
        skip_exit = 3,
        timeout = "3m",
      },
      vendor = { run = { "python", "-c", vendor }, timeout = "5m" },
      configure = {
        run = {
          "cmake",
          "-S",
          ".",
          "-B",
          "build",
          "-G",
          "MinGW Makefiles",
          "-DCMAKE_BUILD_TYPE=Release",
          "-DCMAKE_CXX_COMPILER=g++",
          "-DOPENSSL_ROOT_DIR=" .. mingw,
        },
        timeout = "10m",
      },
      build = { run = { "cmake", "--build", "build", "-j", "8" }, timeout = "40m" },
      ctest = { run = { "ctest", "--test-dir", "build", "--output-on-failure" }, timeout = "20m" },
      -- the API tests start build/ai-desktop.exe (tests/helpers/server.mjs) and end it with the test
      ["api-test"] = { run = { "node", "--test", "tests/*.test.mjs" }, timeout = "20m" },
      -- the sources of the dashboard; the build writes dashboard/, and a difference to what is checked in is an error
      ["ui-install"] = {
        run = { pnpm, "--dir", "ui", "install", "--frozen-lockfile", "--prefer-offline" },
        timeout = "10m",
      },
      ["ui-check"] = { run = { pnpm, "--dir", "ui", "check" }, timeout = "5m" },
      ["ui-test"] = { run = { pnpm, "--dir", "ui", "test" }, timeout = "2m" },
      ["ui-build"] = { run = { "node", "ui/check-build.mjs" }, timeout = "5m" },
      ["e2e-install"] = {
        run = { pnpm, "--dir", "e2e", "install", "--frozen-lockfile", "--prefer-offline" },
        timeout = "10m",
      },
      -- every CSS feature of the dashboard against the target of .mwgrc (Biome useBaseline)
      ["lint-css"] = { run = { pnpm, "--dir", "e2e", "lint:css" }, timeout = "5m" },
      e2e = { run = { pnpm, "--dir", "e2e", "test" }, timeout = "30m" },
    },
  },
}
