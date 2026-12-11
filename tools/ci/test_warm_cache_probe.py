"""Build and run the production warm-cache hint against temporary synthetic files."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--cc", default=os.environ.get("CC","cc"))
    cc = ap.parse_args().cc
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / ("warm.exe" if os.name=="nt" else "warm")
        env = os.environ.copy()
        if os.path.dirname(cc):
            cc = os.path.abspath(cc)
            env["PATH"] = os.path.dirname(cc) + os.pathsep + env.get("PATH","")
        subprocess.run([cc, "-std=c11", "-Wall", "-Wextra", "-Werror",
                        "-I", str(ROOT/"runtime"), str(ROOT/"tools/ci/test_warm_cache_probe.c"),
                        "-o", str(path)], env=env, check=True)
        subprocess.run([str(path)], cwd=tmp, env=env, check=True)
