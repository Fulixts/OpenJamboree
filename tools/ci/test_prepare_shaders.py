"""Launcher shader-preparation contract. No game, compiler, or GPU required."""
import contextlib
import io
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'launcher'))
import prepare


class ShaderSetupTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.games = self.root / 'games'
        self.games.mkdir()
        self.exe = self.games / (prepare.GAME + ('.exe' if os.name == 'nt' else ''))
        self.attempt = self.games / 'openjamboree_shader_attempt.json'
        self.out = io.StringIO()
        self.enter = contextlib.ExitStack()
        self.addCleanup(self.enter.close)
        self.enter.enter_context(contextlib.redirect_stdout(self.out))
        self.enter.enter_context(patch.object(prepare, 'HERE', str(self.root)))
        old_path = sys.path[:]
        self.addCleanup(lambda: sys.path.__setitem__(slice(None), old_path))

    def native_stub(self, sentinel=True):
        # The tests intercept execution of this header. It is never a real runnable image.
        header = (b'MZ' + bytes(58) + (64).to_bytes(4, 'little') + b'PE\0\0'
                  if os.name == 'nt' else b'\x7fELF' + bytes(60))
        self.exe.write_bytes(header + (prepare.PRECOMPILE_PROTOCOL if sentinel else b''))

    def setup_cli(self, *args):
        with patch.object(sys, 'argv', ['prepare.py', *map(str, args)]):
            prepare.main()

    def test_installed_cli_never_executes_legacy_image(self):
        self.native_stub(sentinel=False)
        launcher = self.root / 'launcher'
        launcher.mkdir()
        script = Path(shutil.copy(prepare.__file__, launcher))
        p = subprocess.run([sys.executable, '-B', str(script), '--precompile-shaders'],
                           capture_output=True, text=True, timeout=10)
        self.assertEqual(p.returncode, 2, p.stderr)
        self.assertIn('unsupported_runtime', p.stdout)
        self.assertEqual(json.loads(self.attempt.read_text())['status'], 'skipped')
        # The sentinel in a script or a non-native binary cannot opt it in either.
        self.exe.write_bytes(b'#!script\n' + bytes(128) + prepare.PRECOMPILE_PROTOCOL)
        with patch.object(subprocess, 'run', side_effect=AssertionError('unexpected launch')):
            self.assertEqual(prepare.precompile_shaders(str(self.exe), str(self.games)), 2)

    @unittest.skipUnless(os.name == 'nt' or sys.platform.startswith('linux'), 'native PE/ELF only')
    def test_terminal_status_and_timeout_via_real_child(self):
        self.native_stub()
        real_run = subprocess.run
        ready = 'SWR_PRECOMPILE status=ready reason=cached programs=12'
        for output, rc, expected, reason in (
            (ready, 0, 'ready', 'cached'),
            ('SWR_PRECOMPILE status=skipped reason=no_driver', 2, 'skipped', 'no_driver'),
            ('SWR_PRECOMPILE status=partial reason=budget', 3, 'partial', 'budget'),
            (ready, 3, 'partial', 'unexpected_result_exit_3'),
            (ready + '\nnot the terminal record', 0, 'partial', 'unexpected_result_exit_0'),
            ('no protocol', 0, 'partial', 'unexpected_result_exit_0'),
            (None, 0, 'partial', 'timeout'),
        ):
            with self.subTest(output=output, rc=rc):
                def fixture(argv, **kw):
                    self.assertEqual(argv, [str(self.exe), '--precompile-shaders'])
                    self.assertEqual(kw['cwd'], str(self.games))
                    code = ('import time; time.sleep(20)' if output is None else
                            'import sys; print(%r, file=sys.stderr); sys.exit(%d)' % (output, rc))
                    return real_run([sys.executable, '-B', '-c', code], **kw)
                with patch.object(subprocess, 'run', fixture), \
                        patch.object(prepare, 'PRECOMPILE_TIMEOUT', 0.2 if output is None else 10), \
                        self.assertRaises(SystemExit) as result:
                    self.setup_cli('--precompile-shaders')
                self.assertEqual(result.exception.code, prepare.PRECOMPILE_CODES[expected])
                report = json.loads(self.attempt.read_text())
                self.assertEqual((report['status'], report['reason']), (expected, reason))

    def test_release_setup_default_opt_in_and_fast_path(self):
        # Substitute the build, extraction and seed stages; run the real CLI decision, metadata
        # and completion code on a disposable installation. A skipped warmup must still allow Play.
        for fn in ('start_log', 'nsp_extract', 'check_inputs', 'run_logged', 'run'):
            self.enter.enter_context(patch.object(prepare, fn, return_value=0))
        seed = Mock()
        self.enter.enter_context(patch.dict(sys.modules, shader_seed=seed))
        self.enter.enter_context(patch.dict(os.environ, SWR_SETUP_PRECOMPILE_SHADERS='0'))
        args = []
        for name in ('keys', 'base', 'update'):
            p = self.root / name
            p.touch()
            args.extend(['--' + name, p])
        args.extend(['--release', 'test'])
        main_bin = self.root / 'data' / 'dump' / 'exefs' / 'main'
        main_bin.parent.mkdir(parents=True)
        main_bin.write_bytes(b'synthetic')
        tree = main_bin.parents[1] / 'romfs'
        for name in ('Archive', 'movie', 'nro', 'stream'): (tree / name).mkdir(parents=True)
        for name in ('boot.nbinit', 'ac.nx.archiveconfig'): (tree / name).write_bytes(b'fixture')
        self.enter.enter_context(patch.dict(prepare.KNOWN_MAIN, {prepare.sha256(main_bin): 'fixture'}))
        self.native_stub(sentinel=False)
        ext = '.dll' if os.name == 'nt' else '.dylib' if sys.platform == 'darwin' else '.so'
        (self.games / (prepare.GAME + '_code' + ext)).touch()
        save, cache = self.games / 'save', self.games / 'shader_cache'
        for d in (save, cache):
            d.mkdir()
            (d / 'existing').write_bytes(b'keep')
        marker = self.games / 'openjamboree_build.json'
        self.setup_cli(*args)
        self.assertFalse(self.attempt.exists())
        self.assertTrue((self.games / 'release-test.txt').exists())
        original = marker.read_bytes()
        self.setup_cli(*args, '--precompile-shaders')
        self.assertIn('Already built', self.out.getvalue())
        self.assertTrue(self.attempt.is_file())
        self.assertEqual(marker.read_bytes(), original)
        self.assertEqual(seed.seed.call_count, 2)  # existing setups repair inputs without invoking the build
        self.attempt.unlink()
        marker.unlink()  # fresh setup via the manifest's normal args, not the CLI flag
        with patch.dict(os.environ, SWR_SETUP_PRECOMPILE_SHADERS='1'):
            self.setup_cli(*args)
        self.assertEqual(seed.seed.call_count, 3)
        self.assertEqual(json.loads(self.attempt.read_text())['reason'], 'unsupported_runtime')
        self.assertTrue(marker.exists())
        self.assertTrue((self.games / 'release-test.txt').exists())
        for d in (save, cache): self.assertEqual((d / 'existing').read_bytes(), b'keep')


if __name__ == '__main__':
    unittest.main()
