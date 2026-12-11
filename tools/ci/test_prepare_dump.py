"""Launcher readiness and data-only repair. Synthetic inputs; never build or start a game."""
import contextlib
import hashlib
import io
import json
import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys
import tempfile
import unittest
from types import SimpleNamespace
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'launcher'))
import dump_state
import prepare

MAIN = b'synthetic installed version'
SHA = hashlib.sha256(MAIN).hexdigest()


def populate(root, *, image=False):
    root = Path(root)
    (root / 'exefs').mkdir(parents=True, exist_ok=True)
    (root / 'exefs' / 'main').write_bytes(MAIN)
    if image:
        (root / 'romfs.bin').write_bytes(b'synthetic raw image')
    else:
        for name in dump_state.ROMFS_DIRS: (root / 'romfs' / name).mkdir(parents=True, exist_ok=True)
        for name in dump_state.ROMFS_FILES: (root / 'romfs' / name).write_bytes(b'fixture')


class DumpTest(unittest.TestCase):
    def setUp(self):
        ctx = contextlib.ExitStack()
        self.addCleanup(ctx.close)
        self.root = Path(ctx.enter_context(tempfile.TemporaryDirectory()))
        self.games = self.root / 'games'
        self.games.mkdir()
        self.data = self.root / 'moved library'
        self.dump = self.data / 'dump'
        self.ini = self.games / (prepare.GAME + '.ini')
        self.cfg = b'\xef\xbb\xbf; custom options\r\n[Game]\r\n  game_dump = old-location\r\n[Other]\r\nvolume=12\r\n'
        self.ini.write_bytes(self.cfg)
        args = ['prepare.py', '--release=test', '--data', str(self.data)]
        for name in ('keys', 'base', 'update'):
            p = self.root / name
            p.write_bytes(b'test package')
            args += ['--' + name, str(p)]
        self.save = self.games / (prepare.GAME + '_data') / 'save' / 'slot'
        self.save.parent.mkdir(parents=True)
        self.save.write_bytes(b'personal save')
        ext = '.dll' if os.name == 'nt' else '.dylib' if sys.platform == 'darwin' else '.so'
        self.binaries = [self.games / (prepare.GAME + ('.exe' if os.name == 'nt' else '')),
                         self.games / (prepare.GAME + '_code' + ext)]
        for p in self.binaries: p.write_bytes(b'installed binary fixture')
        ctx.enter_context(patch.object(prepare, 'HERE', str(self.root)))
        ctx.enter_context(patch.dict(prepare.KNOWN_MAIN, {SHA: 'fixture'}))
        self.marker = self.games / 'openjamboree_build.json'
        self.release = self.games / 'release-test.txt'
        self.meta = dict(inputs=prepare.stamp(self.root / 'base', self.root / 'update'), build=prepare.BUILD_VERSION,
                         runtime=prepare.runtime_stamp(), main_sha256=SHA, release='test')
        self.marker.write_text(json.dumps(self.meta))
        self.release.write_text('test')
        ctx.enter_context(patch.object(sys, 'argv', args))
        ctx.enter_context(patch.dict(os.environ, SWR_SETUP_PRECOMPILE_SHADERS='0'))
        for name in ('start_log', 'nsp_extract', 'check_inputs'):
            ctx.enter_context(patch.object(prepare, name, return_value='test-tool'))
        self.build = ctx.enter_context(patch.object(prepare, 'run'))
        self.unpack = ctx.enter_context(patch.object(prepare, 'run_logged', side_effect=self.extract))
        self.out = ctx.enter_context(contextlib.redirect_stdout(io.StringIO()))
        old_path = sys.path[:]
        self.addCleanup(lambda: sys.path.__setitem__(slice(None), old_path))

    def extract(self, args):
        self.assertEqual(args[1:4], [str(self.root / n) for n in ('keys', 'base', 'update')])
        populate(args[4])
        return 0

    def assert_reused(self):
        self.build.assert_not_called()
        self.assertIn('1.00 Already built', self.out.getvalue())
        self.assertEqual(self.save.read_bytes(), b'personal save')
        self.assertEqual(self.marker.read_text(), json.dumps(self.meta))
        self.assertTrue(self.release.exists())
        for p in self.binaries: self.assertEqual(p.read_bytes(), b'installed binary fixture')

    def test_only_exefs_or_partial_tree_is_restored_without_rebuilding(self):
        (self.dump / 'exefs').mkdir(parents=True)
        (self.dump / 'exefs' / 'main').write_bytes(MAIN)
        (self.dump / 'romfs' / 'Archive').mkdir(parents=True)
        (self.dump / 'romfs' / 'old-file').write_bytes(b'preserve')
        (self.dump / 'my-notes').write_bytes(b'keep here')
        prepare.main()
        self.unpack.assert_called_once()
        self.assert_reused()
        self.assertIsNone(dump_state.problem(self.dump, prepare.TITLE))
        backup, = self.data.glob('dump-before-repair-*')
        self.assertEqual((backup / 'romfs' / 'old-file').read_bytes(), b'preserve')
        self.assertEqual((self.dump / 'my-notes').read_bytes(), b'keep here')
        self.assertEqual(self.ini.read_bytes(), self.cfg.replace(b'old-location', str(self.dump).encode()))
        prepare.main()
        self.unpack.assert_called_once()
        self.assert_reused()

    def test_moved_healthy_library_only_relinks_the_effective_key(self):
        populate(self.dump)
        cfg = self.cfg.replace(b'[Game]\r\n', b'[Game]\r\ngame_dump=ignored-earlier-value\r\n')
        self.ini.write_bytes(cfg)
        prepare.main()
        self.unpack.assert_not_called()
        self.assert_reused()
        self.assertEqual(self.ini.read_bytes(), cfg.replace(b'old-location', str(self.dump).encode()))

    def test_valid_custom_dump_and_raw_runtime_image_are_preserved(self):
        custom = self.games / 'old-location'
        populate(custom, image=True)
        prepare.main()
        self.unpack.assert_not_called()
        self.assert_reused()
        self.assertEqual(self.ini.read_bytes(), self.cfg)
        self.assertFalse(self.dump.exists())
        self.assertIsNotNone(dump_state.problem(custom, prepare.TITLE, for_build=True))

    def test_stale_override_and_valid_runtime_fallback(self):
        populate(self.games / (prepare.GAME + '_data'), image=True)
        prepare.main()
        self.unpack.assert_not_called()
        self.assert_reused()
        self.assertEqual(self.ini.read_bytes(), self.cfg.replace(b'old-location', b''))

    def test_empty_raw_image_cannot_shadow_the_restored_tree(self):
        populate(self.dump)
        (self.dump / 'romfs.bin').touch()
        prepare.main()
        self.unpack.assert_called_once()
        self.assert_reused()
        self.assertFalse((self.dump / 'romfs.bin').exists())
        backup, = self.data.glob('dump-before-repair-*')
        self.assertEqual((backup / 'romfs.bin').stat().st_size, 0)

    def test_failed_extraction_never_publishes_or_marks_ready_and_can_retry(self):
        (self.dump / 'romfs').mkdir(parents=True)
        (self.dump / 'romfs' / 'preserve').write_bytes(b'old')
        for kind in ('exit', 'partial', 'wrong game'):
            with self.subTest(kind=kind):
                def bad(args):
                    if kind == 'exit': return 6
                    populate(args[4])
                    if kind == 'partial': (Path(args[4]) / 'romfs' / 'boot.nbinit').unlink()
                    else: (Path(args[4]) / 'exefs' / 'main').write_bytes(b'another version')
                    return 0
                self.unpack.side_effect = bad
                with self.assertRaises(SystemExit): prepare.main()
                self.assertFalse(self.release.exists())
                self.assertTrue(self.marker.exists())  # reuse the known code on the next retry
                self.assertEqual(self.ini.read_bytes(), self.cfg)
                self.assertEqual((self.dump / 'romfs' / 'preserve').read_bytes(), b'old')
                self.assertFalse(list(self.data.glob('dump-before-repair-*')))
                self.build.assert_not_called()
        self.unpack.side_effect = self.extract
        prepare.main()
        self.assert_reused()

    def test_missing_data_cannot_skip_extraction_on_a_required_code_rebuild(self):
        populate(self.dump, image=True)
        self.meta['runtime'] = 'older-source'
        self.marker.write_text(json.dumps(self.meta))
        self.unpack.side_effect = lambda args: 0  # broken extractor claims success but writes nothing
        with self.assertRaises(SystemExit): prepare.main()
        self.unpack.assert_called_once()
        self.assertFalse(self.marker.exists())
        self.assertEqual([c.args[1] for c in self.build.call_args_list], ['Getting the compiler'])
        self.assertEqual((self.dump / 'romfs.bin').read_bytes(), b'synthetic raw image')

    def test_interrupted_publication_puts_old_managed_files_back(self):
        (self.dump / 'romfs').mkdir(parents=True)
        (self.dump / 'romfs' / 'keep').write_bytes(b'old')
        original = Path.rename
        def interrupt(path, dest):
            if path.name == 'romfs' and Path(dest) == self.dump / 'romfs' and path.parent.name == 'dump':
                raise OSError('simulated publication failure')
            return original(path, dest)
        with patch.object(Path, 'rename', interrupt), self.assertRaises(SystemExit):
            prepare.main()
        self.assertEqual((self.dump / 'romfs' / 'keep').read_bytes(), b'old')
        self.assertFalse((self.dump / 'exefs').exists())
        self.assertFalse(self.release.exists())
        self.assertEqual(self.ini.read_bytes(), self.cfg)
        self.build.assert_not_called()

    def test_known_wrong_npdm_title_is_not_accepted(self):
        populate(self.dump)
        meta = bytearray(128 + 24)
        meta[:4] = b'META'
        meta[112:116] = (128).to_bytes(4, 'little')
        meta[128:132] = b'ACI0'
        meta[144:152] = (17).to_bytes(8, 'little')
        (self.dump / 'exefs' / 'main.npdm').write_bytes(meta)
        self.assertIn('another game', dump_state.problem(self.dump, prepare.TITLE))
        prepare.main()
        self.unpack.assert_called_once()
        self.assert_reused()

    def test_read_only_custom_config_survives_failed_relink(self):
        populate(self.dump)
        mode = self.ini.stat().st_mode
        try:
            self.ini.chmod(stat.S_IRUSR)
            with self.assertRaises(SystemExit): prepare.main()
            self.assertFalse(self.release.exists())
            self.assertEqual(self.ini.read_bytes(), self.cfg)
            self.unpack.assert_not_called()
            self.build.assert_not_called()
        finally: self.ini.chmod(mode)

    def test_other_repair_process_cannot_start_an_extraction(self):
        self.data.mkdir(parents=True)
        helper = Path(dump_state.__file__).resolve().parent
        child = ('import sys;sys.path.insert(0,sys.argv[1]);import dump_state;'
                 'dump_state.repair(sys.argv[2],lambda p: print("unexpected extraction"),lambda p: None)')
        with (self.data / '.dump-repair.lock').open('a+b') as lock:
            if os.name == 'nt':
                import msvcrt
                msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl
                fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            p = subprocess.run([sys.executable, '-B', '-c', child, str(helper), str(self.dump)],
                               capture_output=True, text=True, timeout=10)
        self.assertNotEqual(p.returncode, 0)
        self.assertNotIn('unexpected extraction', p.stdout)
        self.assertIn('data repair lock is unavailable', p.stderr)

    def test_windows_easy_setup_pins_both_compiler_invocations(self):
        # Test the real Easy Setup control flow without a dump, a network download or a GPU.
        # A second x86_64-w64-mingw32-gcc on PATH may be an LLVM/libc++ driver.
        self.meta['build'] = -1  # require both runtime and game-code build steps
        self.marker.write_text(json.dumps(self.meta))
        populate(self.dump)
        name = 'x86_64-w64-mingw32-gcc.exe'
        bundled = self.root / 'gcc' / 'Library' / 'bin' / name
        rogue = self.root / 'foreign tools' / name
        for exe in (bundled, rogue):
            exe.parent.mkdir(parents=True)
            exe.touch()
            exe.chmod(0o755)
        for artifact in (prepare.GAME + '.exe', prepare.GAME + '_code.dll'):
            (self.games / artifact).touch()
        windows_os = SimpleNamespace(**{**vars(os), 'name': 'nt'})
        with patch.object(prepare, 'os', windows_os), patch.dict(os.environ, PATH=str(rogue.parent)), \
                patch.object(prepare, 'seed_inputs'):
            prepare.main()
        builds = [c.args[0] for c in self.build.call_args_list if 'switchrecomp.py' in c.args[0][2]]
        self.assertEqual(len(builds), 2)
        self.assertIn('--build-runtime', builds[0])
        self.assertIn('--link', builds[1])
        for argv in builds:
            self.assertIn('--cc', argv)
            self.assertEqual(argv[argv.index('--cc') + 1], str(bundled))
        self.assertEqual(self.save.read_bytes(), b'personal save')

    def test_real_launcher_cannot_report_ready_when_extractor_writes_nothing(self):
        # Unmodified product scripts and actual process/exit codes. Only the NSP extractor is a test
        # double: its metadata matches, but it falsely exits 0 without producing any game data.
        repo = Path(prepare.__file__).resolve().parents[1]
        launcher = self.root / 'launcher'
        launcher.mkdir()
        for name in ('prepare.py', 'dump_state.py', 'report_issue.py'):
            shutil.copyfile(repo / 'launcher' / name, launcher / name)
        tools = self.root / 'tools'
        tools.mkdir()
        if os.name == 'nt':
            cc = shutil.which('gcc') or shutil.which('x86_64-w64-mingw32-gcc') or shutil.which('clang')
            if not cc: self.skipTest('a C compiler is needed for the tiny Windows extractor test double')
            source = self.root / 'extractor_stub.c'
            source.write_text('#include <stdio.h>\n#include <string.h>\n'
                              'int main(int n,char **a){if(n==4&&!strcmp(a[1],"--info")){'
                              'size_t l=strlen(a[3]);puts(l>=4&&!strcmp(a[3]+l-4,"base")?'
                              '"meta 0100965017338000 0 Application":"meta 0100965017338800 458752 Patch");}'
                              'return 0;}\n', encoding='ascii')
            subprocess.run([cc, str(source), '-o', str(tools / 'nsp_extract.exe')], check=True,
                           capture_output=True, timeout=30)
            cmd = [sys.executable, '-I', str(launcher / 'prepare.py')]
        else:
            wrapper = launcher / 'prepare.sh'
            wrapper.write_bytes((repo / 'launcher' / 'prepare.sh').read_bytes().replace(b'\r\n', b'\n'))
            wrapper.chmod(0o755)
            stub = tools / 'nsp_extract' / 'out' / 'nsp_extract'
            stub.parent.mkdir(parents=True)
            stub.write_text('#!/bin/sh\nif [ "$1" = "--info" ]; then case "$3" in\n'
                            '*/base) echo "meta 0100965017338000 0 Application";;\n'
                            '*) echo "meta 0100965017338800 458752 Patch";; esac; fi\nexit 0\n')
            stub.chmod(0o755)
            cmd = [str(wrapper), '-u', str(launcher / 'prepare.py')]
        (self.dump / 'exefs').mkdir(parents=True)
        (self.dump / 'exefs' / 'main').write_bytes(MAIN)
        self.meta['main_sha256'] = next(h for h in prepare.KNOWN_MAIN if h != SHA)
        self.marker.write_text(json.dumps(self.meta))
        p = subprocess.run([*cmd, '--release=test', '--data', str(self.data), '--keys', str(self.root / 'keys'),
                            '--base', str(self.root / 'base'), '--update', str(self.root / 'update')],
                           cwd=self.root, stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=15)
        self.assertEqual(p.returncode, 1, (p.stdout, p.stderr))
        self.assertIn('Restoring missing game data (no code rebuild)', p.stdout)
        self.assertIn('extracted game data is incomplete', p.stdout)
        self.assertNotIn('1.00 Already built', p.stdout)
        self.assertNotIn('Recompiling the game code', p.stdout)
        self.assertFalse(self.release.exists())
        self.assertTrue(self.marker.exists())
        self.assertEqual(self.ini.read_bytes(), self.cfg)


class WindowsCompilerTest(unittest.TestCase):
    @unittest.skipUnless(os.name == 'nt', 'tests the installed native Windows compiler and PE archive')
    def test_release_compiler_links_real_spirv_cross(self):
        repo = Path(prepare.__file__).resolve().parents[1]
        cc = prepare.setup_compiler()
        if not Path(cc).is_file():
            if os.environ.get('GITHUB_ACTIONS') == 'true':
                self.fail('Windows CI must run setup.py before the C++ ABI link smoke')
            self.skipTest('run setup.py --deps-only to install the Windows GCC/G++ pair')
        # Use the actual LSFG wrapper and archive, not a fake linker diagnostic. No shader or game is run.
        with tempfile.TemporaryDirectory() as d:
            main = Path(d) / 'main.c'
            main.write_text('int main(void) { return 0; }\n', encoding='ascii')
            out = Path(d) / 'link-smoke.exe'
            spvc = repo / 'runtime' / 'spvc'
            env = dict(os.environ, PATH=os.path.dirname(cc) + os.pathsep + os.environ.get('PATH', ''))
            cp = subprocess.run([cc, str(main), str(repo / 'runtime' / 'lsfg_spvc.cpp'), '-I', str(spvc),
                                 str(spvc / 'win' / 'libspvc.a'), '-lstdc++', '-static', '-o', str(out)],
                                env=env, capture_output=True, text=True, errors='replace', timeout=120)
            self.assertEqual(cp.returncode, 0, cp.stderr)
            self.assertEqual(subprocess.run([str(out)], timeout=15).returncode, 0)


if __name__ == '__main__':
    unittest.main()
