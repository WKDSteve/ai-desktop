"""Static checks of installer/ai-desktop.iss for the PATH entry (APP-13).

The setup edits the real user PATH, so it is proven by installer/verify-installer.ps1 on a throw-away VM only. These
tests read the script and fail when the shape that proof relies on is lost: a checked-by-default task, the PATH
written only when the task is selected, and the registry type of the value kept.
"""

import re
import unittest
from pathlib import Path

ISS = (Path(__file__).resolve().parent.parent / "installer" / "ai-desktop.iss").read_text(encoding="utf-8")


def code_lines(text: str) -> list[str]:
    """Script lines without Pascal `{ ... }` comments and `;` comment lines."""
    text = re.sub(r"\{[^}]*\}", "", text, flags=re.S)
    return [ln for ln in text.splitlines() if not ln.lstrip().startswith(";")]


class InstallerPathTask(unittest.TestCase):
    def test_task_exists_and_is_checked_by_default(self):
        tasks = [ln for ln in code_lines(ISS) if re.match(r'\s*Name:\s*"addtopath"', ln)]
        self.assertEqual(len(tasks), 1, "one task addtopath")
        # "unchecked" would leave it off in /SILENT and /VERYSILENT.
        self.assertNotIn("unchecked", tasks[0])

    def test_path_is_written_only_when_the_task_is_selected(self):
        calls = [ln for ln in code_lines(ISS) if "AddToUserPath(" in ln and "procedure" not in ln]
        self.assertEqual(len(calls), 1)
        body = "\n".join(code_lines(ISS))
        m = re.search(r"if\b[^;]*?AddToUserPath\(", body, re.S)
        self.assertIsNotNone(m)
        self.assertIn("WizardIsTaskSelected('addtopath')", m.group(0))

    def test_registry_type_of_path_is_kept(self):
        lines = code_lines(ISS)
        expand = [ln for ln in lines if "RegWriteExpandStringValue(HKCU" in ln]
        # One writer only (WriteUserPath), which also writes REG_SZ when the value is one.
        self.assertEqual(len(expand), 1, "REG_EXPAND_SZ is written in one place only")
        body = "\n".join(lines)
        writer = re.search(r"procedure WriteUserPath.*?\nend;", body, re.S)
        self.assertIsNotNone(writer)
        self.assertIn("RegWriteStringValue(HKCU", writer.group(0))
        self.assertIn("RegWriteExpandStringValue(HKCU", writer.group(0))
        self.assertIn("UserPathType", writer.group(0))

    def test_environment_change_is_announced(self):
        self.assertRegex(ISS, r"(?m)^ChangesEnvironment=yes\s*$")


if __name__ == "__main__":
    unittest.main()
