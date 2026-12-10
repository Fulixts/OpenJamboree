"""Exercise Windows shader helper IPC. The CI fixture does not open a GL context."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]
def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--real-gl-id', help='optional, vendor|renderer|version for a real benign shader smoke test')
    ap.add_argument('--cc', type=Path, help='override the native MinGW compiler installed by setup.py')
    args = ap.parse_args()
    if os.name != 'nt':
        ap.error('requires a native Windows compiler and child process')
    cc = args.cc or ROOT / 'gcc' / 'Library' / 'bin' / 'x86_64-w64-mingw32-gcc.exe'
    if not cc.is_file():
        found = shutil.which('x86_64-w64-mingw32-gcc') or shutil.which('gcc')
        if not found:
            ap.error('no MinGW compiler; run setup.py or supply --cc')
        cc = Path(found)
    env = dict(os.environ, PATH=str(cc.parent) + os.pathsep + os.environ.get('PATH', ''))
    env.pop('SWR_TEST_REAL_SHADER_HELPER', None)
    env.pop('SWR_SHP_CRASH_TEST', None)
    with tempfile.TemporaryDirectory(prefix='shader-helper-ipc-') as tmp:
        test = Path(tmp) / 'shader-helper-ipc.exe'
        flags = [] if args.real_gl_id else ['-DSWR_SHADER_HELPER_TEST_DEADLINE_MS=180']
        subprocess.run([str(cc), '-std=gnu11', '-O1', *flags, '-I' + str(ROOT / 'runtime'),
                        str(ROOT / 'tools/ci/test_shader_helper_ipc.c'), str(ROOT / 'runtime/shader_proc.c'),
                        '-static', '-lopengl32', '-lgdi32', '-luser32', '-o', str(test)],
                       check=True, env=env, timeout=90)
        runargs = ['--real-opengl', args.real_gl_id] if args.real_gl_id else []
        subprocess.run([str(test), *runargs], cwd=tmp, env=env, check=True, timeout=45)
        # The child's image can remain mapped briefly after the parent's kill-on-close job
        # is released. Remove only this test binary, boundedly; never ignore a stuck process.
        deadline = time.monotonic() + 5
        while True:
            try:
                test.unlink()
                break
            except PermissionError:
                if time.monotonic() >= deadline:
                    raise
                time.sleep(.05)

if __name__ == '__main__':
    main()
