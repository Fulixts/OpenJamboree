"""Exercise the real runtime CLI in a clean tree, without a dump, save, or a guest module."""
import argparse
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile


def record():
    # Made-up Maxwell vertex shader: zeroed header, bundle control word, unconditional EXIT.
    code = bytes(80) + struct.pack('<QQ', 0, 0xE30000000007000F)
    return struct.pack('<12I', 0x31495753, 0, 0, 0, 0, 0, 0, 0, 0, len(code), 1, 0) + code


def check(runtime, expect):
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        exe = root / ('test-game' + runtime.suffix)
        shutil.copy2(runtime, exe)
        cache = root / 'shader_cache'
        cache.mkdir()
        seed = cache / 'shader_inputs_v1.bin'
        sentinel = root / 'test-game.gl_check'
        log = root / 'test-game.log'
        ini = root / 'test-game.ini'
        sentinel.write_bytes(b'preserve crash diagnostics\n')
        log.write_bytes(b'keep the gameplay log\n')
        ini.write_bytes(b'renderer=opengl\nvolume=0\n')
        protocol = b'SWR_PRECOMPILE_PROTOCOL_1'
        assert protocol+b'\0' in exe.read_bytes()

        def run(status, reason, compiled=0, cached=0):
            p = subprocess.run([str(exe), '--precompile-shaders'], cwd=root,
                               stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                               stderr=subprocess.STDOUT, timeout=30)
            lines = p.stdout.splitlines()
            assert lines.count(protocol) == 1, lines[-8:]
            assert p.returncode == {'ready': 0, 'skipped': 2, 'partial': 3}[status], (p.returncode, lines[-8:])
            expected = f'SWR_PRECOMPILE status={status} reason={reason} compiled={compiled} cached={cached}'
            assert lines[-1].decode() == expected, (lines[-1], expected)
            assert not (root / 'test-game_data').exists()
            assert not (root / 'test-game.prev.log').exists()
            assert log.read_bytes() == b'keep the gameplay log\n'
            assert sentinel.read_bytes() == b'preserve crash diagnostics\n'
            assert ini.read_bytes() == b'renderer=opengl\nvolume=0\n'

        if expect != 'supported':
            seed.write_bytes(record())
            run('skipped', expect)
            assert set(cache.iterdir()) == {seed}
            return
        run('skipped', 'no_seed')
        seed.write_bytes(b'')
        run('skipped', 'empty_seed')
        seed.write_bytes(struct.pack('<12I', 0x31495753, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0) + b'X')
        run('partial', 'invalid_seed')
        seed.write_bytes(record()[:-4])
        run('partial', 'truncated_seed')
        seed.write_bytes(record())
        run('ready', 'seed_verified', compiled=1)
        bins = [p for p in cache.iterdir() if re.fullmatch(r'[a-f0-9]{8}_s[a-f0-9]{16}\.bin', p.name)]
        assert len(bins) == 1
        hit = bins[0]
        timestamp = hit.stat().st_mtime_ns
        run('ready', 'seed_verified', cached=1)
        assert hit.stat().st_mtime_ns == timestamp
        hit.write_bytes(b'bad')
        run('ready', 'seed_verified', compiled=1)
        # Big enough to pass an optional warm-up presence hint, but truncated: never a verified hit.
        hit.write_bytes(struct.pack('<II', 0, 32) + b'x')
        run('ready', 'seed_verified', compiled=1)
        seed.write_bytes(record() + b'x')
        run('partial', 'invalid_seed', cached=1)
        assert set(cache.iterdir()) == {seed, hit}


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('runtime', type=Path)
    p.add_argument('--expect', default='supported', choices=('supported', 'no_gl_context',
                   'no_program_binaries', 'no_gl_backend', 'no_separable_programs', 'compiler_unavailable'))
    a = p.parse_args()
    check(a.runtime.resolve(), a.expect)
    print('Shader preparation CLI checks passed:', a.expect)
