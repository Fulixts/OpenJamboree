# SwitchRecomp - Copyright 2026 MZ Labs
# Licensed under the GNU Affero General Public License v3.0, see LICENSE.txt and NOTICE.txt.
# Forks and derived works have to keep the credit to SwitchRecomp by MZ Labs and the startup screen.
"""Generated object replay with real small C objects; no guest assets, game or graphics."""
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import unittest
from unittest.mock import patch

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO))
import switchrecomp as swr


class CacheTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.win = os.name == 'nt'
        candidate = 'x86_64-w64-mingw32-gcc' if cls.win else 'clang' if sys.platform == 'darwin' else 'gcc'
        cls.cc = swr.find_cc(os.environ.get('SWR_CACHE_TEST_CC', candidate), cls.win)
        if not cls.cc:
            if os.environ.get('CI') == 'true': raise RuntimeError('the CI job must provide its native GCC/Clang')
            raise unittest.SkipTest('a native GCC/Clang is needed for the tiny C fixture')

    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix='swr build #$ ')
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.rt = self.root / 'runtime'
        self.out = self.root / 'output'
        self.rt.mkdir(); self.out.mkdir()
        self.cpu = self.rt / 'cpu.h'
        self.cpu.write_text('#ifndef CPU_TEST_H\n#define CPU_TEST_H\n#include <stddef.h>\n#include "layout.h"\n'
                            'static inline int value(CPU *c) { return c->x + BIAS; }\nint helper(CPU*);\n#endif\n')
        self.layout = self.rt / 'layout.h'
        self.layout.write_text('typedef struct { int x; } CPU;\n#define BIAS 1\n')
        self.helper_detail = self.rt / 'detail.h'
        self.helper_detail.write_text('#define OFFSET 1\n')
        self.helper = self.rt / 'cpu_helpers.c'
        self.helper.write_text('#include "cpu.h"\n#include "detail.h"\nint helper(CPU *c) { return value(c) + OFFSET + 1; }\n')
        self.sources = [self.out / name for name in ('module.c', 'code_000.c', 'code_001.c')]
        self.sources[0].write_text('#include "cpu.h"\n#include "cpu_helpers.c"\nint mod(CPU *c){return helper(c);}\n')
        self.sources[1].write_text('#include "cpu.h"\nint c0(CPU *c){return helper(c)+1;}\n')
        self.sources[2].write_text('#include "cpu.h"\nint c1(CPU *c){return value(c)+2;}\n')
        setup = patch.object(swr, 'RT', str(self.rt)); setup.start(); self.addCleanup(setup.stop)
        self.calls = []
        self.run_cc = swr.run_cc

    def build(self, opt='0', extra=(), extra_compile=None):
        self.calls.clear()
        def run(argv, *args, **kwargs):
            self.calls.append(Path(argv[argv.index('-c') + 1]).name)
            if self.win: kwargs['creationflags'] = 0x4000   # below normal, for local workstation tests
            result = self.run_cc(argv, *args, **kwargs)
            if extra_compile: extra_compile()
            return result
        with patch.object(swr, 'run_cc', side_effect=run):
            return swr.compile_all(self.sources, self.cc, opt, self.out, self.win, 1, lambda _: None, extra)

    @staticmethod
    def edit(file, old, new):
        times = file.stat(); data = file.read_bytes(); changed = data.replace(old, new)
        assert len(data) == len(changed) and data != changed
        file.write_bytes(changed)
        os.utime(file, ns=(times.st_atime_ns, times.st_mtime_ns))

    def test_helper_body_and_its_transitive_header_recompile_only_module(self):
        first = self.build(); self.assertEqual(len(self.calls), 3)
        self.assertEqual(self.build(), first); self.assertEqual(self.calls, [])
        self.edit(self.helper, b'OFFSET + 1', b'OFFSET + 2')
        second = self.build(); self.assertEqual(self.calls, ['module.c'])
        self.assertNotEqual(second[0], first[0]); self.assertEqual(second[1:], first[1:])
        self.edit(self.helper_detail, b'OFFSET 1', b'OFFSET 2')
        self.build(); self.assertEqual(self.calls, ['module.c'])
        self.edit(self.layout, b'BIAS 1', b'BIAS 2')
        self.build(); self.assertEqual(len(self.calls), 3)

    def test_content_not_timestamps_flags_and_abi(self):
        self.build(); f = self.sources[1]
        t = f.stat()
        os.utime(f, ns=(t.st_atime_ns, t.st_mtime_ns + 5_000_000_000))
        self.build(); self.assertEqual(self.calls, [])
        self.edit(f, b'helper(c)+1', b'helper(c)+2')
        self.build(); self.assertEqual(self.calls, ['code_000.c'])
        self.build(opt='1'); self.assertEqual(len(self.calls), 3)
        with patch.object(swr, 'ABI', swr.ABI + 1):
            self.build(); self.assertEqual(len(self.calls), 3)
        probe = swr.ObjectKeys.query
        def updated(instance, args):
            output = probe(instance, args)
            return output + b' synthetic compiler revision' if args == ['--version'] and output else output
        with patch.object(swr.ObjectKeys, 'query', updated):
            self.build(); self.assertEqual(len(self.calls), 3)

    @unittest.skipIf(sys.platform == 'darwin', 'fixture models the GCC driver, not Apple Clang')
    def test_optional_compiler_specs_changes_without_driver_or_source_changes(self):
        specs = self.root / 'driver.specs'; specs.write_text('%include_noerr <local-test.specs>\n')
        optional = self.root / 'local-test.specs'
        probe = swr.ObjectKeys.query
        def locate(instance, args):
            if args == ['-print-file-name=specs']: return os.fsencode(specs)
            if args == ['-print-file-name=local-test.specs']:
                return os.fsencode(optional) if optional.exists() else b'local-test.specs'
            return probe(instance, args)
        with patch.object(swr.ObjectKeys, 'query', locate):
            self.build(); self.assertEqual(len(self.calls), 3)
            self.build(); self.assertEqual(self.calls, [])
            optional.write_text('*cc1:\n-DTEST=1\n')
            self.build(); self.assertEqual(len(self.calls), 3)
            self.edit(optional, b'TEST=1', b'TEST=2')
            self.build(); self.assertEqual(len(self.calls), 3)

    def test_shadowed_include_and_nonstandard_generated_source(self):
        self.build()
        shadow = self.out / 'cpu.h'
        shadow.write_text(self.cpu.read_text().replace('"layout.h"', '"shadow.h"'))
        shadow.with_name('shadow.h').write_text(self.layout.read_text().replace('BIAS 1', 'BIAS 4'))
        self.build(); self.assertEqual(len(self.calls), 3)
        custom = self.out / 'only_one.h'; custom.write_text('#define TAIL 2\n')
        f = self.sources[2]
        f.write_text('#include "cpu.h"\n#include "only_one.h"\nint c1(CPU *c){return value(c)+TAIL;}\n')
        self.build(); self.assertEqual(self.calls, ['code_001.c'])
        self.build(); self.assertEqual(self.calls, [])
        self.edit(custom, b'TAIL 2', b'TAIL 3')
        self.build(); self.assertEqual(self.calls, ['code_001.c'])

    def test_unverifiable_cache_and_errors_do_not_publish(self):
        legacy = self.out / 'code_000.1234567890.o'; legacy.write_bytes(b'old cache sentinel')
        before = self.build(); self.assertEqual(len(self.calls), 3)
        self.assertEqual(legacy.read_bytes(), b'old cache sentinel')
        Path(before[1]).write_bytes(b'truncated object')
        self.build(); self.assertEqual(self.calls, ['code_000.c'])
        Path(before[2] + '.sha256').unlink()
        self.build(); self.assertEqual(self.calls, ['code_001.c'])
        seen = set(self.out.iterdir())
        self.sources[2].write_text('#include "cpu.h"\nint broken=;\n')
        with self.assertRaisesRegex(SystemExit, 'Compilation failed'):
            self.build()
        self.assertEqual(set(self.out.iterdir()), seen)

    def test_unavailable_probe_or_opaque_flags_build_without_reuse(self):
        probe = swr.ObjectKeys.query
        def unsupported(instance, args):
            return None if '-M' in args else probe(instance, args)
        with patch.object(swr.ObjectKeys, 'query', unsupported):
            self.build(); self.assertEqual(len(self.calls), 3)
            self.build(); self.assertEqual(len(self.calls), 3)
        self.build(extra=['-DPRIVATE_VARIANT=1']); self.assertEqual(len(self.calls), 3)
        self.build(extra=['-DPRIVATE_VARIANT=1']); self.assertEqual(len(self.calls), 3)
        self.assertFalse(list(self.out.glob('*.sha256')))

    def test_header_changed_during_compile_cancels_publication(self):
        initial = self.build(); baseline = set(self.out.iterdir())
        self.edit(self.helper, b'OFFSET + 1', b'OFFSET + 2')
        def change(): self.edit(self.layout, b'BIAS 1', b'BIAS 2')
        with self.assertRaisesRegex(SystemExit, 'Build inputs changed'):
            self.build(extra_compile=change)
        self.assertEqual(set(self.out.iterdir()), baseline)
        self.assertTrue(all(Path(p).is_file() for p in initial))

    def test_concurrent_cache_publication_has_unique_staging_names(self):
        src = self.sources[1]; outputs = []; staged = threading.Barrier(2); lock = threading.Lock()
        def run(argv, *args, **kw):
            with lock: outputs.append(argv[argv.index('-o') + 1])
            staged.wait(timeout=20)
            if self.win: kw['creationflags'] = 0x4000
            return self.run_cc(argv, *args, **kw)
        def build():
            return swr.compile_all([src], self.cc, '0', self.out, self.win, 1, lambda _: None)[0]
        with patch.object(swr, 'run_cc', side_effect=run), ThreadPoolExecutor(max_workers=2) as pool:
            a = pool.submit(build); b = pool.submit(build)
            self.assertEqual(a.result(timeout=30), b.result(timeout=30))
        self.assertEqual(len(set(outputs)), 2)
        self.assertFalse(list(self.out.glob('.swr-objects-*')))
        obj = a.result(); sig = Path(obj + '.sha256').read_text().split()[0]
        self.assertTrue(swr._verified_object(obj, sig))

    def test_two_processes_cannot_generate_and_link_in_the_same_output(self):
        program = 'import sys, switchrecomp as s;\nwith s.generated_build_lock(sys.argv[1]): print("acquired")'
        with swr.generated_build_lock(self.out):
            child = subprocess.run([sys.executable, '-B', '-c', program, str(self.out)], cwd=REPO,
                                   capture_output=True, text=True, timeout=10)
            self.assertNotEqual(child.returncode, 0)
            self.assertIn('build in progress', child.stderr)
        child = subprocess.run([sys.executable, '-B', '-c', program, str(self.out)], cwd=REPO,
                               capture_output=True, text=True, timeout=10)
        self.assertEqual(child.returncode, 0, child.stderr)
        self.assertEqual(child.stdout.strip(), 'acquired')


if __name__ == '__main__':
    unittest.main()
