"""Exercise the real subprocess-to-launcher stdout route without a game dump."""
import contextlib
import io
import os
import shutil
import subprocess
import tempfile
import time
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


class InputStageLogTest(unittest.TestCase):
    def test_active_reader_is_identifiable_before_it_returns(self):
        repo = Path(__file__).resolve().parents[2]
        cc = os.getenv("CC") or shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
        self.assertIsNotNone(cc, "set CC to a C compiler for the synthetic reader")
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            launcher = root / "launcher"
            launcher.mkdir()
            for filename in ("prepare.py", "report_issue.py"):
                shutil.copy2(repo / "launcher" / filename, launcher / filename)
            if os.name == "nt":
                start = [sys.executable, "-u", str(launcher / "prepare.py")]
                reader = root / "tools" / "nsp_extract.exe"
            else:
                # Test the entry published in the launcher manifest, including line endings on a Windows checkout.
                script = launcher / "prepare.sh"
                script.write_bytes((repo / "launcher" / "prepare.sh").read_bytes().replace(b"\r\n", b"\n"))
                start = ["sh", str(script), "-u", str(launcher / "prepare.py")]
                reader = root / "tools" / "nsp_extract" / "out" / "nsp_extract"
            reader.parent.mkdir(parents=True)
            subprocess.run([cc, str(repo / "tools/ci/setup_metadata_fixture.c"), "-o", str(reader)], check=True)
            for role in ("keys", "base", "update"):
                p = root / ("fixture-" + role + ".pkg")
                p.touch()
                start += ["--" + role, str(p)]
            with subprocess.Popen(start, cwd=root, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT, text=True, errors="replace") as child:
                try:
                    progress = "progress 0.01 Checking your copy of the game"
                    for role in ("base", "update"):
                        gate = root / (role + ".waiting")
                        deadline = time.monotonic() + 10
                        while not gate.exists() and child.poll() is None and time.monotonic() < deadline:
                            time.sleep(.02)
                        self.assertTrue(gate.exists(), role + " reader didn't enter")
                        log = (root / "games" / "setup.log").read_text(encoding="utf-8").splitlines()
                        self.assertTrue("setup: preparing the game package reader" in log, "reader start marker missing")
                        self.assertEqual(log[-1], "setup: reading " + role + " package metadata (--info)")
                        self.assertEqual([line for line in log if line.startswith("progress ")], [progress])
                        (root / (role + ".go")).touch()
                finally:
                    # Release both stages even on assertion failure; don't leave a test reader behind.
                    for role in ("base", "update"):
                        (root / (role + ".go")).touch()
                    output, _ = child.communicate(timeout=15)
            self.assertEqual(child.returncode, 1)
            self.assertIn("Your update is version v1.", output)



if __name__ == "__main__":
    unittest.main()
