"""Tests of scripts/build-install.sh and scripts/uninstall.sh, the Linux way to build ai-desktop and install it. cmake, curl and
the other tools are stand-ins that note how they were called, HOME and the checkout are folders of the test:
nothing is built, downloaded or installed.

    python -m unittest discover -s tools -p "test_*.py"
"""

import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SCRIPTS = ROOT / "scripts"
TOOLS = (
    "sh", "bash", "cat", "chmod", "cut", "dirname", "getconf", "grep", "head", "kill", "mkdir", "mktemp", "mv", "rm",
    "rmdir", "sed", "seq", "sha256sum", "sleep",
)

# The cmake of the tests: `--build` makes the program, `--install` copies it; the program waits like a server.
CMAKE = r"""
case "$1" in
    --version) echo "cmake version 3.28.1"; exit 0 ;;
    --build)
        echo "cmake build" >> "$LOG"
        [ -z "${FAIL_BUILD:-}" ] || exit 7
        printf '#!/bin/sh\nexec sleep 20\n' > "$2/ai-desktop"
        chmod +x "$2/ai-desktop" ;;
    --install)
        echo "cmake install $4" >> "$LOG"
        mkdir -p "$4"
        cat "$2/ai-desktop" > "$4/ai-desktop"
        chmod +x "$4/ai-desktop" ;;
    *) mkdir -p "$4"; echo "cmake configure" >> "$LOG" ;;
esac
"""

# The curl of the tests: the server answers /health, nothing else is there (a download fails).
CURL = r"""
for url; do :; done
case "$url" in
    */health) echo '{"status":"ready"}' ;;
    *) echo "curl $url" >> "$LOG"; exit 22 ;;
esac
"""


@unittest.skipIf(os.name == "nt", "n/a: a script for Linux and macOS (Windows has the .ps1)")
class BuildInstall(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.tmp = Path(folder.name).resolve()
        self.bin, self.home, self.root = self.tmp / "bin", self.tmp / "home", self.tmp / "checkout"
        for path in (self.bin, self.home, self.root / "scripts"):
            path.mkdir(parents=True)
        self.log = self.tmp / "log"
        # Only these programs exist for the script: a cargo or pnpm of the machine is never found.
        for name in TOOLS:
            found = shutil.which(name)
            self.assertIsNotNone(found, name)
            (self.bin / name).symlink_to(found)
        self.stub("id", "echo 1000")
        self.stub("uname", 'if [ "${1:-}" = -m ]; then echo x86_64; else echo Linux; fi')
        self.stub("cmake", CMAKE)
        self.stub("curl", CURL)
        self.stub("c++", "echo c++ test")
        for name in ("build-install.sh", "uninstall.sh", "setup.sh"):
            shutil.copy2(SCRIPTS / name, self.root / "scripts")
        # The two headers are there (setup.sh leaves files it does not know alone), so nothing is fetched.
        for name in ("nlohmann/json.hpp", "httplib.h"):
            path = self.root / "third_party" / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("", encoding="utf-8")
        self.app = self.home / ".local/share/ai-desktop/app/ai-desktop"
        self.launcher = self.home / ".local/bin/ai-desktop"

    def stub(self, name, body):
        path = self.bin / name
        path.unlink(missing_ok=True)
        path.write_text(f"#!/bin/sh\n{body}\n", encoding="utf-8")
        path.chmod(0o755)

    def run_script(self, name, *args, **env):
        base = {"PATH": str(self.bin), "HOME": str(self.home), "TMPDIR": str(self.tmp), "LOG": str(self.log)}
        return subprocess.run(
            [str(self.root / "scripts" / name), *args],
            cwd=self.tmp, env={**base, **env}, capture_output=True, text=True, timeout=120,
        )

    def calls(self):
        return self.log.read_text(encoding="utf-8").splitlines() if self.log.exists() else []

    def ok(self, done):
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)

    def refused(self, done, text):
        self.assertNotEqual(done.returncode, 0, done.stdout)
        self.assertIn(text, done.stderr)

    def steps(self):
        return [c for c in self.calls() if c.startswith("cmake")]

    def test_it_builds_and_installs_through_setup_and_uninstall_takes_it_away(self):
        self.ok(self.run_script("build-install.sh"))
        self.assertEqual(self.steps(), ["cmake configure", "cmake build", f"cmake install {self.app.parent}"])
        self.assertTrue(os.access(self.app, os.X_OK))
        self.assertIn(str(self.app), self.launcher.read_text(encoding="utf-8"))

        self.ok(self.run_script("uninstall.sh"))
        self.assertFalse(self.app.exists())
        self.assertFalse(self.launcher.exists())
        again = self.run_script("uninstall.sh")
        self.ok(again)
        self.assertIn("nothing to do", again.stdout)

    def test_build_only_installs_nothing(self):
        self.ok(self.run_script("build-install.sh", "--build-only"))
        self.assertEqual(self.steps(), ["cmake configure", "cmake build"])
        self.assertTrue((self.root / "build/ai-desktop").exists())
        self.assertEqual(list(self.home.iterdir()), [])

    def test_the_places_of_setup_are_followed_by_both(self):
        places = {"AI_DESKTOP_PREFIX": str(self.tmp / "my prefix"), "AI_DESKTOP_BIN_DIR": str(self.tmp / "my bin")}
        self.ok(self.run_script("build-install.sh", **places))
        self.assertTrue((self.tmp / "my prefix/app/ai-desktop").exists())
        self.ok(self.run_script("uninstall.sh", **places))
        self.assertFalse((self.tmp / "my prefix").exists())
        self.assertFalse((self.tmp / "my bin/ai-desktop").exists())
        self.assertEqual(list(self.home.iterdir()), [])

    def test_a_build_that_fails_is_a_failure_and_installs_nothing(self):
        self.assertNotEqual(self.run_script("build-install.sh", FAIL_BUILD="1").returncode, 0)
        self.assertEqual(list(self.home.iterdir()), [])

    def test_root_may_build_but_not_install(self):
        self.stub("id", "echo 0")
        self.refused(self.run_script("build-install.sh"), "root")
        self.refused(self.run_script("uninstall.sh"), "root")
        self.assertEqual(self.calls(), [])
        self.ok(self.run_script("build-install.sh", "--build-only"))

    def test_an_unknown_option_is_refused(self):
        self.refused(self.run_script("build-install.sh", "--build-onyl"), "unknown option: --build-onyl")
        self.refused(self.run_script("uninstall.sh", "--purge"), "unknown option: --purge")
        self.assertEqual(self.calls(), [])


if __name__ == "__main__":
    unittest.main()
