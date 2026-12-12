"""Regression for the runtime build driver. No game, graphics driver or network required."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
import switchrecomp as s

CC = None


class RuntimeBuildTests(unittest.TestCase):
    def test_concurrency_order_flags_and_failure(self):
        with tempfile.TemporaryDirectory(prefix='runtime build test ') as td:
            dst = Path(td) / ('old.exe' if os.name == 'nt' else 'old')
            dst.write_bytes(b'last good runtime')
            src = ['one/same.c', 'two/same.cpp', 'main.c']
            objects, completions, links = {}, [], []
            first, second = threading.Event(), threading.Event()
            lock = threading.Lock()
            def cc(argv, compiler):
                self.assertEqual(compiler, 'testcc')
                if '-c' in argv:
                    file, obj = argv[argv.index('-c') + 1], argv[argv.index('-o') + 1]
                    self.assertIn('-DCOMPILE_FEATURE', argv)
                    self.assertNotIn('-lorder', argv)
                    self.assertEqual('-std=gnu17' in argv, file.endswith('.c'))
                    if file == src[0]:  # second finishes first, but order at link must not change
                        first.set()
                        self.assertTrue(second.wait(5))
                    if file == src[1]: self.assertTrue(first.wait(5))
                    Path(obj).write_text(file)
                    with lock:
                        objects[file] = obj
                        completions.append(file)
                    if file == src[1]: second.set()
                else:
                    self.assertEqual([objects[x] for x in src], argv[1:argv.index('-o')])
                    self.assertEqual(len(set(objects.values())), len(src))
                    self.assertNotIn('-DCOMPILE_FEATURE', argv)
                    self.assertEqual(argv[-2:], ['-lorder', '-ldependency'])
                    self.assertEqual(dst.read_bytes(), b'last good runtime')
                    Path(argv[argv.index('-o') + 1]).write_bytes(b'new runtime')
                    links.append(True)
            def build(jobs):
                s._build_runtime_units('testcc', src, str(dst), ['-DCOMPILE_FEATURE'],
                                       ['-lorder', '-ldependency'], ['-std=gnu17'], jobs, lambda m: None)
            with mock.patch.object(s, 'run_cc', side_effect=cc): build(2)
            self.assertLess(completions.index(src[1]), completions.index(src[0]))
            self.assertEqual(links, [True])
            self.assertEqual(dst.read_bytes(), b'new runtime')
            self.assertEqual(list(Path(td).iterdir()), [dst])
            for fail in ('compile', 'link'):
                calls = []
                def broken(argv, compiler):
                    kind = 'compile' if '-c' in argv else 'link'
                    calls.append(kind)
                    Path(argv[argv.index('-o') + 1]).write_bytes(b'partial result')
                    if kind == fail: return 'intentional failure'
                with self.subTest(fail=fail), mock.patch.object(s, 'run_cc', side_effect=broken):
                    with self.assertRaisesRegex(SystemExit, 'intentional failure'): build(1)
                    self.assertEqual(calls.count('link'), int(fail == 'link'))
                    self.assertEqual(dst.read_bytes(), b'new runtime')
                    self.assertEqual(list(Path(td).iterdir()), [dst])

    def test_limits(self):
        key = 'process_cpu_count' if hasattr(os, 'process_cpu_count') else 'cpu_count'
        with mock.patch.object(os, key, return_value=32):
            self.assertEqual(s._runtime_workers(None), 8)
            self.assertEqual(s._runtime_workers(48), 8)
            self.assertEqual(s._runtime_workers(1), 1)
            with self.assertRaises(ValueError): s._runtime_workers(0)
        with mock.patch.object(os, key, return_value=1):
            self.assertEqual(s._runtime_workers(8), 1)

    def test_backend_flags(self):
        cases = [(True, False, 'win32'), (False, False, 'x11'), (False, True, 'sdl'), (False, True, 'headless')]
        for win, mac, backend in cases:
            with self.subTest(backend=backend), mock.patch.object(s, 'MAC', mac), \
                    mock.patch.object(s.os.path, 'isfile', return_value=True), \
                    mock.patch.dict(os.environ, {'SWR_NO_NVN': '', 'SWR_NO_EDENVK': ''}), \
                    mock.patch.object(s, 'sdl3_flags', return_value=(['-Isdl with spaces'], ['-framework', 'Cocoa'])), \
                    mock.patch.object(s, '_build_runtime_units') as build:
                s.build_runtime('mock-gcc', 'out', win, backend, print, jobs=1)
                _, files, _, cflags, ldflags, dialect, jobs, _ = build.call_args.args
                self.assertEqual(jobs, 1)
                self.assertEqual(dialect, [] if mac or win else ['-std=gnu17'])
                self.assertEqual('-DSWR_RECORD_AUDIO' in cflags, win)
                self.assertEqual('-DSWR_BACKEND_SDL' in cflags, backend == 'sdl')
                self.assertEqual('-DSWR_HAVE_NVN' in cflags, backend in ('x11','win32'))
                self.assertNotIn('-DSWR_HAVE_NVN', ldflags)
                self.assertEqual('-Isdl with spaces' in cflags, backend == 'sdl')
                self.assertEqual('-framework' in ldflags, backend == 'sdl')
                self.assertNotIn('-framework', cflags)
                self.assertIn('-DSWR_HAVE_VP9', cflags)
                self.assertEqual('-rdynamic' in ldflags, not win and not mac)
                self.assertEqual('-mwindows' in cflags, win)
                self.assertEqual('-mwindows' in ldflags, win)
                self.assertTrue(any(Path(f).name == 'backend_' + backend + '.c' for f in files))
                self.assertFalse(any(flag.endswith('.a') for flag in cflags))
                self.assertTrue(any(flag.endswith('libvpx.a') for flag in ldflags))
                if backend != 'headless':
                    self.assertLess(next(i for i,f in enumerate(ldflags) if f.endswith('libmbedtls.a')),
                                    next(i for i,f in enumerate(ldflags) if f.endswith('libnghttp2.a')))

    def test_native_mixed_sources(self):
        # Deliberately share a basename across C and C++, including a path with spaces.
        win = os.name == 'nt'
        compiler = s.find_cc(CC, win)
        if not compiler or s.is_tcc(compiler):
            self.fail('Set --cc to a native GCC/Clang driver with C++ support.')
        with tempfile.TemporaryDirectory(prefix='runtime mixed test ') as temp:
            d = Path(temp)
            sources = [d/'a'/'peer.c', d/'b'/'peer.cpp', d/'main.c']
            texts = ['int first(void){return BASE;}',
                     'extern "C" int second(void){static_assert(sizeof(int)>=4,"int"); return BASE+1;}',
                     '#include <stdio.h>\nint first(void); int second(void); int main(void){printf("%d\\n", first()+second()); return 0;}']
            for p, txt in zip(sources, texts):
                p.parent.mkdir(exist_ok=True)
                p.write_text(txt, encoding='ascii')
            exe = d/('program.exe' if win else 'program')
            for jobs in (1, 2):
                s._build_runtime_units(compiler, list(map(str, sources)), str(exe),
                                       ['-DBASE=20'], [], ['-std=gnu17'], jobs, lambda m: None)
                self.assertEqual(subprocess.check_output([str(exe)], env=s.cc_env(compiler)).strip(), b'41')
            with self.assertRaisesRegex(SystemExit, 'peer.c'):
                sources[0].write_text('#error force compiler failure\n', encoding='ascii')
                s._build_runtime_units(compiler, list(map(str, sources)), str(exe),
                                       ['-DBASE=20'], [], [], 2, lambda m: None)
            self.assertEqual(subprocess.check_output([str(exe)], env=s.cc_env(compiler)).strip(), b'41')


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--cc')
    options, rest = parser.parse_known_args()
    CC = options.cc
    unittest.main(argv=[sys.argv[0]] + rest)
