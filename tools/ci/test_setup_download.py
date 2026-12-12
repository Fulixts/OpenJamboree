"""Drive the manifest setup command on invented inputs, no game content or network."""
import hashlib
import io
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
import urllib.error
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tool'))
import get_deps

# Child processes run unmodified prepare.py -> setup.py --deps-only -> get_deps.py. Substitute
# only input metadata and the HTTP transport. Select the Windows dependency path on non-Windows
# workers, too. All fixture code and generated artifacts stay in the temporary installation.
STUBS = r'''
import io, os, subprocess, sys, time, urllib.error, urllib.request
real_run = subprocess.run
def run(cmd, *args, **kwargs):
    if isinstance(cmd, list) and len(cmd) == 4 and cmd[1] == '--info' and os.path.basename(cmd[0]) in ('nsp_extract', 'nsp_extract.exe'):
        meta = '0100965017338000 0 Application' if os.path.basename(cmd[3]) == 'base' else '0100965017338800 458752 Patch'
        return subprocess.CompletedProcess(cmd, 0, 'meta ' + meta + '\n', '')
    return real_run(cmd, *args, **kwargs)
subprocess.run = run
if os.path.basename(sys.argv[0]) in ('setup.py', 'get_deps.py'):
    sys.platform = 'win32'
def refused(url, **kwargs):
    print('fixture: HTTP request', flush=True)
    raise urllib.error.HTTPError('https://example.invalid/?private-url-marker', 451,
        'private-reason-marker', {'Link': 'private-header-marker'}, io.BytesIO(b'private-body-marker'))
urllib.request.urlopen = refused
time.sleep = lambda s: None
'''


class SetupDownloadTest(unittest.TestCase):
    def test_compiler_451_stops_setup_without_retry_or_disclosure(self):
        for gcc_present in (False, True):  # GCC child command, or the G++ package fetched by setup.py
            with self.subTest(gcc_present=gcc_present), tempfile.TemporaryDirectory() as d:
                root = Path(d)
                for f in ('launcher/prepare.py', 'launcher/report_issue.py', 'setup.py', 'tool/get_deps.py'):
                    (root / f).parent.mkdir(parents=True, exist_ok=True)
                    shutil.copyfile(ROOT / f, root / f)
                for n in ('base', 'update', 'keys'):
                    (root / n).touch()
                extractor = root / 'tools' / ('nsp_extract.exe' if os.name == 'nt' else 'nsp_extract')
                extractor.parent.mkdir()
                extractor.touch()
                if gcc_present:
                    gcc = root / 'gcc/Library/bin/x86_64-w64-mingw32-gcc.exe'
                    gcc.parent.mkdir(parents=True)
                    gcc.touch()
                (root / 'sitecustomize.py').write_text(STUBS, encoding='ascii')
                args = json.loads((ROOT / 'recomplauncher.json').read_text())['prepare']['args']
                values = {'{install}': str(root), '{data}': str(root / 'data'), '{input:game}': str(root / 'base'),
                          '{input:update}': str(root / 'update'), '{input:keys}': str(root / 'keys')}
                for marker, val in values.items():
                    args = [a.replace(marker, val) for a in args]
                p = subprocess.run([sys.executable, *args], cwd=root, stdin=subprocess.DEVNULL,
                                   env=dict(os.environ, PYTHONPATH=str(root), PYTHONNOUSERSITE='1'),
                                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=25)
                self.assertEqual(p.returncode, 1, p.stdout)
                self.assertIn('0.03 Getting the compiler', p.stdout)
                log = (root / 'games/setup.log').read_text(encoding='utf-8')
                self.assertEqual(log.splitlines().count('fixture: HTTP request'), 1)
                self.assertTrue(any(line.startswith('Download refused: HTTP 451')
                                    for line in p.stdout.splitlines()[-10:]))  # launcher's visible tail
                for output in (log, p.stdout):
                    self.assertIn('HTTP 451 (Unavailable For Legal Reasons)', output)
                    self.assertNotIn('trying again...', output)
                    self.assertNotIn('check the internet connection', output)
                    self.assertNotIn('Traceback (most recent call last)', output)
                    for part in ('url', 'reason', 'header', 'body'):
                        self.assertNotIn('private-' + part + '-marker', output)
                    self.assertNotIn('0.08 Unpacking', output)
                self.assertFalse((root / 'games/openjamboree_build.json').exists())
                self.assertFalse(any((root / 'gcc/_downloads').glob('*')))

    def test_other_http_errors_keep_the_existing_retry_and_integrity_check(self):
        payload = b'local fixture'
        sha = hashlib.sha256(payload).hexdigest()
        for code in (403, 503):
            with self.subTest(code=code), tempfile.TemporaryDirectory() as d:
                cache = str(Path(d) / 'cache')
                err = urllib.error.HTTPError('https://example.invalid', code, 'fixture response', {}, None)
                with patch.object(get_deps.urllib.request, 'urlopen', side_effect=[err, io.BytesIO(b"bad"), io.BytesIO(payload)]) as request, \
                        patch.object(get_deps.time, 'sleep') as sleep, patch('builtins.print'):
                    self.assertEqual(get_deps.fetch('https://example.invalid', sha, cache, tries=3), payload)
                    self.assertEqual(request.call_count, 3)
                    self.assertEqual(sleep.call_count, 2)
                self.assertEqual(Path(cache).read_bytes(), payload)


if __name__ == '__main__':
    unittest.main()
