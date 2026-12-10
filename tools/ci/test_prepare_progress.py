"""Exercise the real subprocess-to-launcher stdout route without a game dump."""
import contextlib
import io
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "launcher"))
import prepare


class CompileProgressTest(unittest.TestCase):
    def test_tool_output_and_real_milestones(self):
        lines = ["Analyzing the code...", "  C generated: 20/50 chunks (5s)",
                 "  C generated: 51/50 chunks (6s)", "  compiled 20/100 (2s)", "compiled 11/0 (2s)",
                 "  compiled 110/100 (3s)", "other output",
                 "  compiled 100/100 (20s)", "Linking SuperMarioPartyJamboree_code.dll ...",
                 "Linking failed:"]
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            prepare.run([sys.executable, "-c", "print(" + repr("\n".join(lines)) + ")"],
                        "compile", prepare.compile_progress)
        printed = out.getvalue().splitlines()
        self.assertEqual([s for s in printed if not s.startswith("progress ")], lines)
        self.assertEqual([s for s in printed if s.startswith("progress ")],
                         ["progress 0.45 Analyzing game code",
                          "progress 0.47 Generating game code: 20/50 chunks",
                          "progress 0.58 Compiling game code: 20/100 files",
                          "progress 0.90 Compiling game code: 100/100 files",
                          "progress 0.92 Linking compiled game code"])

    def test_failure_stays_a_failure(self):
        with contextlib.redirect_stdout(io.StringIO()), self.assertRaises(SystemExit):
            prepare.run([sys.executable, "-c", "raise SystemExit(7)"], "compile",
                        prepare.compile_progress)


if __name__ == "__main__":
    unittest.main()
