"""Compile and execute the actual optional BC3 queue and file-publish helper, using synthetic bytes only."""
import argparse
from pathlib import Path
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--cc", default=os.environ.get("CC", "cc"))
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="openjamboree-test-bc3-") as temp:
        base = Path(temp)
        exe = base / ("queue-test.exe" if os.name == "nt" else "queue-test")
        fs = base / "cache"
        fs.mkdir()
        cmd = [args.cc, "-std=gnu11", "-O2", "-I", str(ROOT / "runtime"),
               str(Path(__file__).with_suffix(".c")), "-o", str(exe)]
        if os.name != "nt":
            cmd.append("-pthread")
        subprocess.run(cmd, check=True, timeout=90)
        def run(*argv, expect=0):
            result = subprocess.run([str(exe), str(fs), *argv], timeout=12)
            if result.returncode != expect:
                raise RuntimeError(f"{argv}: expected {expect}; got {result.returncode}")
        run("queue")
        final = fs / "t99.bc3"
        run("file", "0", "51")
        committed = bytes([51]) * 19
        assert final.read_bytes() == committed
        for mode in ("1", "2", "3", "7"):  # short/failed write, failed close or rename
            run("file", mode, "170", expect=9)
            assert final.read_bytes() == committed and not list(fs.glob("*.tmp"))
        run("file", "6", "85", "104")  # restart an interrupted descriptor write
        assert (fs / "t104.bc3").read_bytes() == bytes([85]) * 19
        run("diskqueue", "fallback-fail")
        assert final.read_bytes() == committed and not list(fs.glob("*.tmp"))
        run("diskqueue", "fail")
        assert final.read_bytes() == committed and not list(fs.glob("*.tmp"))
        run("diskqueue", "ok")
        assert (fs / "t100.bc3").read_bytes() == bytes([0x37]) * 8
        assert (fs / "t101.bc3").read_bytes() == bytes([0x84]) * 8
        run("diskqueue", "fallback")
        assert (fs / "t102.bc3").read_bytes() == bytes([0x37]) * 8
        # Abrupt process termination before publish can leave an ignored temporary,
        # but cannot alter a previous final or expose an incomplete new final.
        run("file", "4", "170", expect=88)
        assert final.read_bytes() == committed and len(list(fs.glob("*.tmp"))) == 1
        run("file", "4", "170", "103", expect=88)
        assert not (fs / "t103.bc3").exists() and len(list(fs.glob("*.tmp"))) == 2
        run("file", "0", "68", "103")
        assert (fs / "t103.bc3").read_bytes() == bytes([68]) * 19
        # Ordinary process streams still flush after a timed-out optional write.
        # The existing final stays intact; no partially written cache is published.
        previous = b"previous complete texture"
        (fs / "t141.bc3").write_bytes(previous)
        run("deadline")
        assert (fs / "normal.log").read_bytes() == b"exit log"
        assert (fs / "normal.save").read_bytes() == b"save data"
        assert (fs / "t141.bc3").read_bytes() == previous
    print("Bounded BC3 writer: queue, fallback, drain and atomic publication gates passed.")

if __name__ == "__main__":
    main()
