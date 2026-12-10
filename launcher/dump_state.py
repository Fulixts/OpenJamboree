"""Check the Jamboree setup's own dump/layout. Do not discover, download or remove player data."""
import os
from pathlib import Path
import re
import shutil
import stat
import tempfile

# The six Jamboree entries already checked by runtime/svc_fs.c:romfs_check (not a whole-dump checksum).
ROMFS_DIRS = ('Archive', 'movie', 'nro', 'stream')
ROMFS_FILES = ('boot.nbinit', 'ac.nx.archiveconfig')


def _nonempty(path):
    return path.is_file() and path.stat().st_size > 0


def problem(root, title, *, for_build=False):
    root = Path(root)
    if not _nonempty(root / 'exefs' / 'main'): return 'exefs/main is missing or empty'
    # Like runtime/main.c:dump_ok, reject a known different title; this optional file may not carry an ID.
    npdm = root / 'exefs' / 'main.npdm'
    if npdm.is_file():
        with npdm.open('rb') as f:
            header = f.read(128)
            if len(header) == 128 and header[:4] == b'META':
                f.seek(int.from_bytes(header[0x70:0x74], 'little'))
                aci = f.read(24)
                if len(aci) == 24 and aci[:4] == b'ACI0':
                    tid = int.from_bytes(aci[16:24], 'little')
                    if tid and tid != int(title, 16): return 'main.npdm belongs to another game'
    raw = root / 'romfs.bin'
    if raw.exists():
        # romfs_init opens an image *before* checking the directory. An empty one hides a good tree.
        if not _nonempty(raw): return 'romfs.bin is empty or not a file'
        if not for_build: return None
    # nxloader finds the game's deferred NRO modules in this extracted tree when rebuilding.
    tree = root / 'romfs'
    missing = [p for p in ROMFS_DIRS if not (tree / p).is_dir()]
    missing += [p for p in ROMFS_FILES if not _nonempty(tree / p)]
    return 'romfs is missing ' + ', '.join(missing) if missing else None


LINK = re.compile(rb'(?m)^([ \t]*game_dump[ \t]*=[ \t]*)[^\r\n]*')


def read_ini(ini):
    try: return ini.read_bytes()
    except FileNotFoundError: return None


def configured(data):
    # The runtime ignores section names and uses the last uncommented assignment.
    matches = list(LINK.finditer(data or b''))
    return matches[-1].group().partition(b'=')[2].strip().decode('utf-8') if matches else ''


def relink(ini, before, value):
    """Replace only the effective game_dump field, preserving comments, options, BOM and line endings."""
    if '\r' in value or '\n' in value: raise OSError('cannot store a newline in game_dump')
    if ini.is_symlink(): raise OSError('the custom INI is a symlink; set game_dump in its target')
    if before is not None and not ini.stat().st_mode & (stat.S_IWUSR | stat.S_IWGRP | stat.S_IWOTH):
        raise OSError('the custom INI is read-only; update game_dump or allow setup to change it')
    raw = before or b''
    val = value.encode('utf-8')
    matches = list(LINK.finditer(raw))
    if matches:
        m = matches[-1]
        after = raw[:m.end(1)] + val + raw[m.end():]
    else:
        eol = b'\r\n' if b'\r\n' in raw else b'\n'
        after = raw + (eol if raw and not raw.endswith(b'\n') else b'') + b'[Game]' + eol + b'game_dump=' + val + eol
    f = tempfile.NamedTemporaryFile(dir=ini.parent, delete=False)
    tmp = Path(f.name)
    try:
        with f: f.write(after); f.flush(); os.fsync(f.fileno())
        if before is not None: shutil.copymode(ini, tmp)
        now = read_ini(ini)
        if now == after: return  # another setup already made this exact repair
        if now != before: raise OSError('the game INI changed during setup; retry with the game closed')
        os.replace(tmp, ini)
    finally:
        if tmp.exists(): tmp.unlink()


def repair(target, extract, validate, already_ready=None):
    """Validate a fresh extraction first. Back up only the managed data replaced, never saves or settings."""
    target = Path(target)
    target.parent.mkdir(parents=True, exist_ok=True)
    if (target.is_symlink() or getattr(os.path, 'isjunction', lambda _: False)(target)
            or (target.exists() and not target.is_dir())):
        raise OSError('the setup dump is not a regular directory; choose a new --data folder')
    # A second setup must not interleave renames with this one or spend another 5 GB on staging.
    # Keep the lock file in place. Closing the handle releases the OS lock even after a crash.
    with (target.parent / '.dump-repair.lock').open('a+b') as lock:
        try:
            if os.name == 'nt':
                import msvcrt
                lock.seek(0); msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl
                fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError as e: raise OSError('the data repair lock is unavailable; retry after other setups close') from e
        if already_ready and already_ready(target): return None
        return _restore(target, extract, validate)


def _restore(target, extract, validate):
    with tempfile.TemporaryDirectory(prefix='.dump-restore-', dir=target.parent) as work:
        fresh = Path(work) / 'dump'
        extract(str(fresh))
        validate(str(fresh))
        if not target.exists():
            fresh.rename(target); return None
        old = [p for p in ('exefs', 'romfs', 'romfs.bin') if os.path.lexists(target / p)]
        backup = Path(tempfile.mkdtemp(prefix='dump-before-repair-', dir=target.parent)) if old else None
        moved, added = [], []
        try:
            for p in old:
                (target / p).rename(backup / p); moved.append(p)
            for p in ('exefs', 'romfs'):
                (fresh / p).rename(target / p); added.append(p)
        except OSError:
            for p in reversed(added): (target / p).rename(fresh / p)
            for p in reversed(moved): (backup / p).rename(target / p)
            if backup: backup.rmdir()
            raise
        return backup
