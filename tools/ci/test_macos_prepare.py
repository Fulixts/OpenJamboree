"""Check the actual arm64 SDL helper and, on a Mac, the release's setup entry points. No dump or GPU."""
import argparse
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys


def check_image(prepare, runtime):
    data = runtime.read_bytes()
    marker = prepare.PRECOMPILE_PROTOCOL + b'\0'
    assert prepare.macos_precompile_image(data), 'built arm64 SDL helper did not advertise the CLI'
    old = data.replace(marker, bytes(len(marker)))
    cases = {
        'old helper': old,
        'tag in trailer': old + b'\0' + marker,
        'longer tag': data.replace(marker, marker[:-1] + b'0'),
        'tag within longer string': data.replace(b'\0' + marker, b'x' + marker),
        'marker but no CLI switch': data.replace(b'--precompile-shaders\0', bytes(21)),
        'shell script': b'#!/bin/sh\n' + marker + bytes(100),
        'truncated': data[:data.index(marker) + len(marker)],
        'tag outside literal section': data.replace(b'__cstring' + bytes(7), b'__unused' + bytes(8)),
    }
    # These are copies, not executable fixtures. None of them may be started to probe support.
    def field(offset, value):
        return data[:offset] + struct.pack('<I', value) + data[offset + 4:]

    cases.update({
        'fat binary': field(0, 0xbebafeca), 'x86_64': field(4, 0x01000007),
        'arm64e': field(8, 2), 'dylib': field(12, 6), 'bad load command': field(36, 0),
    })
    at = 32
    for _ in range(struct.unpack_from('<I', data, 16)[0]):
        cmd, size = struct.unpack_from('<2I', data, at)
        if cmd == 0x32: cases['iOS executable'] = field(at + 8, 2)
        at += size
    assert 'iOS executable' in cases
    for reason, sample in cases.items():
        assert not prepare.macos_precompile_image(sample), reason


def check_package(prepare, pkg, runtime):
    extractor = prepare.nsp_extract_path()
    assert extractor and Path(extractor).is_relative_to(pkg), 'packaged extractor was not found'
    result = subprocess.run([extractor], cwd=pkg, capture_output=True, timeout=30)
    assert result.returncode == 2 and b'usage: nsp_extract ' in result.stderr, (result.returncode, result.stderr)

    manifest = json.loads((pkg / 'recomplauncher.json').read_text())
    launcher, = (pkg / p for p in manifest['prepare']['program'] if not p.endswith('.exe'))
    game, = (pkg / p for p in manifest['start']['program'] if not p.endswith('.exe'))
    game.parent.mkdir(exist_ok=True)
    assert not game.exists(), 'the release must not contain a built game'
    shutil.copy2(runtime, game)  # switchrecomp installs these exact bytes under the game name
    assert prepare.supports_precompile(game)
    ini = game.with_suffix('.ini')
    ini.write_bytes(b'renderer=opengl\nvolume=0\n')
    # Native + dummy rules out a graphics context even if this runner has Mesa. The CLI must
    # report the driver's precise skip, not unsupported_runtime, a successful warmup, or Play.
    args = [s.replace('{install}', str(pkg)) for s in manifest['prepare']['args'][:2]]
    env = dict(os.environ, SDL_VIDEO_DRIVER='dummy', SDL_AUDIO_DRIVER='dummy', SWR_GL_PROVIDER='native')
    result = subprocess.run([launcher, *args, '--precompile-shaders'], cwd=pkg, env=env,
                            stdin=subprocess.DEVNULL, capture_output=True, timeout=30)
    assert result.returncode == 2, (result.returncode, result.stdout, result.stderr)
    report = game.parent / 'openjamboree_shader_attempt.json'
    status = json.loads(report.read_text())
    assert (status['status'], status['reason']) == ('skipped', 'no_gl_context'), status
    assert ini.read_bytes() == b'renderer=opengl\nvolume=0\n'
    assert set(game.parent.iterdir()) == {game, ini, report}, 'a gameplay or build file was created'


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('runtime', type=Path, help='bin/runtime_macos_sdl from setup.py')
    mode = p.add_mutually_exclusive_group(required=True)
    mode.add_argument('--headers-only', action='store_true', help='static checks only, also work on non-Mac hosts')
    mode.add_argument('--package', type=Path, help='freshly unpacked release in a disposable folder on macOS')
    args = p.parse_args()
    pkg = args.package.resolve() if args.package else Path(__file__).resolve().parents[2]
    sys.path.insert(0, str(pkg / 'launcher'))
    import prepare
    check_image(prepare, args.runtime)
    if args.package:
        assert sys.platform == 'darwin', 'package execution requires macOS'
        check_package(prepare, pkg, args.runtime)
    print('macOS shader helper checks passed (' + ('package entry points' if args.package else 'headers only') + ')')
