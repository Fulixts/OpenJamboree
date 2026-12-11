"""Repair of launcher shader inputs: synthetic local archives only, no GPU, compiler or game."""
import contextlib
import errno
import io
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

REPO = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(REPO / 'launcher'), str(REPO / 'tools')]
import prepare
import shader_seed as seed


def write_fixture(romfs):
    """One invented, uncompressed ASST/BNSH with a fragment program (no game or driver shader)."""
    code = struct.pack('<I', 5 << 10) + bytes(108)
    area = bytes(0x30) + code
    control = bytearray(0x880)
    control[:8] = seed.CTL
    payload = bytearray(0x1000)
    payload[:4] = b'BNSH'
    struct.pack_into('<QQII', payload, 64, 256, len(payload), len(area), len(control))
    payload[256:256 + len(control)] = control
    payload.extend(area)
    entry = bytearray(64)
    entry[:4] = b'ASST'
    struct.pack_into('<II', entry, 0x14, len(payload), len(payload))
    entry[0x1c:0x22] = b'_SHARC'
    struct.pack_into('<Q', entry, 0x38, len(entry))
    (romfs / 'Archive').mkdir(parents=True, exist_ok=True)
    (romfs / 'Archive' / 'fixture.bea').write_bytes(entry + payload)
    return seed.record(4, code, b'')


def effect_payload():
    """An invented BNSH with a long control allocation and a small constant bank."""
    control_off, control_size = 0x100, 0x2400
    code_off = control_off + control_size + 0x20
    code = struct.pack('<I', 5 << 10) + bytes(108)
    constants = struct.pack('<II', 64, 96)
    payload = bytearray(code_off)
    payload[:4] = b'BNSH'
    struct.pack_into('<QQII', payload, 0x40, control_off, code_off, 0x30 + len(code) + len(constants), control_size)
    payload[control_off:control_off + 8] = seed.CTL
    struct.pack_into('<II', payload, control_off + 0x700, 0x30 + len(code), 0x30 + len(code) + len(constants))
    payload.extend(bytes(0x30) + code + constants)
    return payload, code + constants, constants


def write_effect_entry(path, data, *, decoded_size=None, offset=0x40):
    entry = bytearray(0x40)
    entry[:4] = b'ASST'
    struct.pack_into('<II', entry, 0x14, len(data), len(data) if decoded_size is None else decoded_size)
    entry[0x1c:0x23] = b'_VFX2SH'
    struct.pack_into('<Q', entry, 0x38, offset)
    path.write_bytes(entry + data)


class RepairTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.games = self.root / 'games'
        self.cache = self.games / 'shader_cache'
        self.cache.mkdir(parents=True)
        self.inputs = self.cache / 'shader_inputs_v1.bin'
        self.mark = self.cache / 'seeded_v1'
        self.data = self.root / 'custom data'
        self.romfs = self.data / 'dump' / 'romfs'
        (self.romfs / 'Archive').mkdir(parents=True)
        self.exe = self.games / (prepare.GAME + ('.exe' if os.name == 'nt' else ''))
        self.exe.write_bytes(b'legacy test image; never executable')
        self.out = io.StringIO()
        old_path = sys.path[:]
        self.addCleanup(lambda: sys.path.__setitem__(slice(None), old_path))

    def run_seed(self):
        seed.seed(str(self.romfs), str(self.games), say=lambda msg: print(msg, file=self.out))

    def test_extended_control_is_extracted_and_published_once(self):
        payload, code, constants = effect_payload()
        write_effect_entry(self.romfs / 'Archive' / 'effect.bea', payload)
        expect = seed.record(4, code, constants)
        self.assertEqual(list(seed.programs(payload)), [(4, code, constants)])
        self.run_seed()
        self.assertEqual(self.inputs.read_bytes(), expect)
        self.mark.unlink()
        self.run_seed()
        self.assertEqual(self.inputs.read_bytes(), expect)

    def test_truncated_or_overlapping_controls_do_not_make_a_seed(self):
        payload, _, _ = effect_payload()
        variants = [('truncated payload', payload[:-1])]
        for name, field, fmt, value in (
                ('control shorter than fixed header', 0x54, '<I', 0x87f),
                ('control end beyond asset', 0x54, '<I', len(payload)),
                ('control overlaps code', 0x54, '<I', 0x2450),
                ('code offset outside asset', 0x48, '<Q', len(payload) + 1),
                ('constant range outside code', 0x804, '<I', len(payload))):
            bad = bytearray(payload)
            struct.pack_into(fmt, bad, field, value)
            variants.append((name, bad))
        for name, bad in variants:
            with self.subTest(case=name):
                self.assertEqual(list(seed.programs(bad)), [])
                write_effect_entry(self.romfs / 'Archive' / 'effect.bea', bad)
                self.run_seed()
                self.assertFalse(self.inputs.exists())
                self.assertFalse(self.mark.exists())

    def test_asset_bounds_are_checked_before_decoding(self):
        file = self.romfs / 'Archive' / 'effect.bea'
        decoder = lambda *_: self.fail('invalid archive must not reach the decoder')
        for size, offset in ((seed.MAX_ASSET + 1, 0x40), (8, 0), (8, 0x50), (0, 0x40)):
            with self.subTest(decoded=size, offset=offset):
                write_effect_entry(file, b'abc', decoded_size=size, offset=offset)
                self.assertEqual(list(seed.assets(file, decoder)), [])
        write_effect_entry(file, b'abc', decoded_size=8)
        with patch.object(seed, 'MAX_ARCHIVE', 0x40):
            self.assertEqual(list(seed.assets(file, decoder)), [])
        self.assertEqual(list(seed.assets(file, lambda data, cap: b'123456789')), [])
        self.assertEqual(list(seed.assets(file, lambda data, cap: b'1234')), [])

    def test_compressed_long_control_requires_one_complete_frame_and_exact_size(self):
        payload, code, constants = effect_payload()
        try:
            from compression import zstd
            compressed = zstd.compress(payload)
        except ImportError:
            try:
                import zstandard
            except ImportError:
                self.skipTest('no local zstd decoder')
            compressed = zstandard.ZstdCompressor().compress(payload)
        file = self.romfs / 'Archive' / 'effect.bea'
        for data, size in ((compressed[:-1], len(payload)), (compressed, len(payload) - 1),
                           (compressed + compressed, len(payload))):
            with self.subTest(encoded=len(data), decoded=size):
                write_effect_entry(file, data, decoded_size=size)
                self.run_seed()
                self.assertFalse(self.inputs.exists())
                self.assertFalse(self.mark.exists())
        write_effect_entry(file, compressed, decoded_size=len(payload))
        self.run_seed()
        self.assertEqual(self.inputs.read_bytes(), seed.record(4, code, constants))

    def test_empty_or_orphan_then_retry_and_recover_lost_marker(self):
        self.mark.write_text('0\n')  # old setup used to consider this a success
        self.run_seed()
        self.assertFalse(self.mark.exists())
        self.assertFalse(self.inputs.exists())
        expected = write_fixture(self.romfs)
        self.mark.write_text('12\n')  # missing inputs with a positive marker
        self.run_seed()
        self.assertEqual(self.inputs.read_bytes(), expected)
        self.assertEqual(int(self.mark.read_text()), 1)
        ts = self.inputs.stat().st_mtime_ns
        with patch.object(seed, 'collect', side_effect=AssertionError('must not rescan a valid seed')):
            self.run_seed()
        self.mark.unlink()
        self.run_seed()
        self.assertEqual(self.inputs.read_bytes(), expected)
        self.assertEqual(self.inputs.stat().st_mtime_ns, ts)

    def test_zero_byte_old_inputs(self):
        want = write_fixture(self.romfs)
        self.inputs.touch()
        self.mark.write_text('1\n')
        self.run_seed()
        self.assertEqual(self.inputs.read_bytes(), want)
        self.assertEqual(int(self.mark.read_text()), 1)

    @unittest.skipIf(os.name == 'nt', 'POSIX fallback for filesystems without hard links')
    def test_install_on_a_volume_without_hard_links(self):
        expected = write_fixture(self.romfs)
        with patch.object(os, 'link', side_effect=OSError(errno.EOPNOTSUPP, 'no links here')):
            self.run_seed()
        self.assertEqual(self.inputs.read_bytes(), expected)
        self.assertEqual(int(self.mark.read_text()), 1)

    def test_do_not_replace_a_player_record_added_during_collection(self):
        want = write_fixture(self.romfs)
        player = seed.record(0, bytes(120), b'')
        collect = seed.collect
        def in_play(*args, **kw):
            self.inputs.write_bytes(player)
            return collect(*args, **kw)
        with patch.object(seed, 'collect', side_effect=in_play):
            self.run_seed()
        self.assertEqual(self.inputs.read_bytes(), player + want)

    def test_incomplete_or_unknown_input_is_preserved_unmarked(self):
        good = write_fixture(self.romfs)
        # Bad magic, bad stage, too many constant reads, truncated body or extra partial header.
        for bad in (b'X' + good[1:], good[:4] + struct.pack('<I', 99) + good[8:],
                    good[:32] + struct.pack('<I', 257) + good[36:], good[:-1], good + b'?'):
            with self.subTest(size=len(bad)):
                self.inputs.write_bytes(bad)
                self.mark.write_text('1\n')
                self.run_seed()
                self.assertEqual(self.inputs.read_bytes(), bad)
                self.assertFalse(self.mark.exists())

    def test_generation_failure_does_not_publish_partial_inputs(self):
        player = seed.record(4, b'P' * 108, b'')
        self.inputs.write_bytes(player)
        rec = seed.record
        def fail_second(st, code, c1, ai):
            if ai: raise OSError('simulated seed generation failure')
            return rec(st, code, c1, ai)
        with patch.object(seed, 'collect', return_value=[(0, b'X' * 108, b'')]), \
                patch.object(seed, 'record', side_effect=fail_second), self.assertRaises(OSError):
            self.run_seed()
        self.assertEqual(self.inputs.read_bytes(), player)
        self.assertFalse(self.mark.exists())
        self.assertFalse(list(self.cache.glob('.seed-*')))
        expected = write_fixture(self.romfs)
        self.run_seed()
        self.assertEqual(self.inputs.read_bytes(), player + expected)
        self.assertEqual(int(self.mark.read_text()), 1)

    def test_simultaneous_seed_writer_skips_and_later_retries(self):
        expected = write_fixture(self.romfs)
        args = [sys.executable, '-B', seed.__file__, str(self.romfs), str(self.games)]
        with open(self.cache / '.seeded_v1.lock', 'a+b') as held:
            self.assertTrue(seed._lock(held))
            p = subprocess.run(args, capture_output=True, text=True, timeout=10)
            self.assertEqual(p.returncode, 0, p.stderr)
            self.assertIn('in progress', p.stdout)
            self.assertFalse(self.mark.exists())
            self.assertFalse(self.inputs.exists())
        p = subprocess.run(args, capture_output=True, text=True, timeout=10)
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertEqual(self.inputs.read_bytes(), expected)
        self.assertEqual(int(self.mark.read_text()), 1)

    def test_installed_cli_repairs_linked_dump_without_boot_build_or_network(self):
        # No data under the default root; the same relative game_dump= used by the game is enough.
        expected = write_fixture(self.romfs)
        (self.root / 'launcher').mkdir()
        (self.root / 'tools').mkdir()
        script = shutil.copy(prepare.__file__, self.root / 'launcher')
        shutil.copy(seed.__file__, self.root / 'tools')
        ini = self.games / (prepare.GAME + '.ini')
        ini.write_text('[Game]\ngame_dump=../custom data/dump\n', encoding='utf-8')
        save = self.games / 'save'
        save.write_bytes(b'keep')
        self.mark.write_text('9\n')
        for extra in (['--data', str(self.root / 'wrong')], [], ['--data', str(self.data)]):
            p = subprocess.run([sys.executable, '-B', script, '--precompile-shaders', *extra],
                               cwd=self.root, capture_output=True, text=True, timeout=10)
            self.assertEqual(p.returncode, 2, p.stderr)  # old stub remains unexecuted
            self.assertIn('unsupported_runtime', p.stdout)
            if extra and extra[-1].endswith('wrong'):
                self.assertFalse(self.inputs.exists())  # no probing other paths for an explicit --data
                self.assertFalse(self.mark.exists())
            else:
                self.assertEqual(self.inputs.read_bytes(), expected)
                self.assertEqual(int(self.mark.read_text()), 1)
        self.assertEqual(save.read_bytes(), b'keep')
        self.assertEqual(ini.read_text(), '[Game]\ngame_dump=../custom data/dump\n')

    def test_fresh_setup_failure_still_ready_then_already_built_repairs(self):
        args = ['prepare.py', '--release=test', '--data', str(self.data)]
        for name in ('keys', 'base', 'update'):
            path = self.root / name
            path.touch()
            args += ['--' + name, str(path)]
        exefs = self.data / 'dump' / 'exefs'
        exefs.mkdir()
        main = exefs / 'main'
        main.write_bytes(b'synthetic')
        for name in ('movie', 'nro', 'stream'): (self.romfs / name).mkdir()
        for name in ('boot.nbinit', 'ac.nx.archiveconfig'): (self.romfs / name).write_bytes(b'fixture')
        ext = '.dll' if os.name == 'nt' else '.dylib' if sys.platform == 'darwin' else '.so'
        (self.games / (prepare.GAME + '_code' + ext)).touch()
        marker = self.games / 'openjamboree_build.json'
        with contextlib.ExitStack() as stack:
            for fn in ('start_log', 'nsp_extract', 'check_inputs', 'run_logged'):
                stack.enter_context(patch.object(prepare, fn, return_value=0))
            build = stack.enter_context(patch.object(prepare, 'run'))
            stack.enter_context(patch.object(prepare, 'HERE', str(self.root)))
            stack.enter_context(patch.dict(prepare.KNOWN_MAIN, {prepare.sha256(main): 'fixture'}))
            stack.enter_context(contextlib.redirect_stdout(self.out))
            stack.enter_context(patch.object(sys, 'argv', args))
            stack.enter_context(patch.dict(os.environ, SWR_SETUP_PRECOMPILE_SHADERS='0'))
            with patch.object(seed, 'collect', side_effect=OSError('unreadable fixture')):
                prepare.main()
            self.assertIn('shader seed skipped', self.out.getvalue())
            self.assertIn('1.00 Ready', self.out.getvalue())
            self.assertFalse(self.mark.exists())
            self.assertFalse(self.inputs.exists())
            old = marker.read_bytes()
            self.assertTrue((self.games / 'release-test.txt').is_file())
            self.assertTrue(build.called)
            build.reset_mock()
            self.mark.write_text('123\n')
            expected = write_fixture(self.romfs)
            prepare.main()
            build.assert_not_called()
            self.assertIn('1.00 Already built', self.out.getvalue())
            self.assertEqual(self.inputs.read_bytes(), expected)
            self.assertEqual(marker.read_bytes(), old)


if __name__ == '__main__':
    unittest.main()
