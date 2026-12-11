# OpenJamboree - shader seed: the game's own shader programs, read from the player's dump, written as the runtime's
# "saved translation inputs" (shader_cache/shader_inputs_v1.bin, runtime/gpu_gl.c inputs_load). At start the runtime
# translates them and compiles whatever isn't in its binary cache yet in the background, so a new install doesn't
# compile every shader the first time a scene needs it (the black/frozen first visits).
#
# Nothing from the game is in this file or in the repo: it runs on the player's PC, on their dump (launcher/prepare.py).
#
#   python tools/shader_seed.py <romfs folder> <game folder>      append the seed once (shader_cache/seeded_v1 marks it)
#   python tools/shader_seed.py <romfs folder> --check <inputs>   how many records of a played inputs file the seed covers
#   python tools/shader_seed.py --selftest                         the parser on a made-up BNSH
#
# Where the programs are: romfs/Archive/*.bea are SCNE archives of ASST entries (+0x14 compressed size, +0x18 size,
# +0x1c type, +0x38 data offset; zstd when the sizes differ). _SHARC (BFSHA), _SHARCPK, _VFX2SH (effects),
# _LYTSH (layouts, a SARC) and untyped entries hold BNSH files.
# BNSH ShaderCode entries hold two u64 offsets from the BNSH start, then u32 code and control sizes. The control
# is at least 0x880 bytes and may include trailing data. The code area is a 0x30-byte header, then SPH/instructions. The NVN
# section's +0x700/+0x704 give the shader's embedded constants (bank c1) inside the code area. The translator reads
# c1 for indirect branch tables, so those words go in the record as its constant reads.
import errno, os, re, struct, sys, tempfile

INPUTS_MAGIC = 0x31495753
CTL = bytes.fromhex('3412769801000000')   # NVN control section, version 1 (Switch 1)
SPH_STAGE = {1: 0, 2: 1, 3: 2, 4: 3, 5: 4}  # SPH shader type -> runtime ST_VS, ST_TCS, ST_TES, ST_GS, ST_FS
SHADER_ASSETS = (b'_SHARC', b'_SHARCPK', b'_VFX2SH', b'_LYTSH', b'')   # model, effect, layout shaders; untyped BNSH
MAX_CODE, MAX_READS = 0x10000, 256         # runtime limits (inputs_load)
MIN_CONTROL = 0x880                        # fixed fields, not the full variable-sized control allocation
MAX_ARCHIVE = 256 << 20                    # cap the enclosing local .bea before reading it
ASSET_WINDOW_LOG = 27
MAX_ASSET = 1 << ASSET_WINDOW_LOG           # cap both ASST sizes and the zstd window
# Archives in roughly the order a player meets them, their shaders queued first (measured on a resumed party: the
# opening/title flow, menus, plaza, effects and characters, then the board). _SystemBuiltin* hold ~2,000 variants of
# which play used one, so they go last.
ORDER = ('flow', 'menu', 'bq', 'font', 'message', 'libbex', 'libca', 'chara', 'bd', 'object', '_SystemLighting',
         '_SystemModel', '_SystemPostFx', '_Resident', 'ca', 'kb', 'mgm', 'mg', 'rc', 'extra', '_SystemBuiltin')


def unzstd(install_deps=False):
    """Decode one ASST frame, with explicit output and window bounds in either Python implementation."""
    try:
        from compression import zstd
    except ImportError:
        zstd = None
    if zstd is not None:
        def decompress(data, expected):
            if not 0 < expected <= MAX_ASSET: raise ValueError('invalid ASST output limit')
            if zstd.get_frame_info(data).decompressed_size not in (None, expected):
                raise ValueError('incorrect ASST decompressed size')
            d = zstd.ZstdDecompressor(options={zstd.DecompressionParameter.window_log_max: ASSET_WINDOW_LOG})
            out = d.decompress(data, expected + 1)
            if len(out) != expected or not d.eof or d.unused_data:
                raise ValueError('invalid ASST compressed frame')
            return out
        return decompress

    tool = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'tool')
    pylib = os.path.join(tool, 'pylib')
    if pylib not in sys.path: sys.path.insert(0, pylib)
    zstandard = None
    def decompress(data, expected):
        nonlocal zstandard
        if not 0 < expected <= MAX_ASSET: raise ValueError('invalid ASST output limit')
        if zstandard is None:
            try:
                import zstandard
            except ImportError:
                if not install_deps: raise  # setup retry may only use an already available decoder
                if tool not in sys.path: sys.path.insert(0, tool)
                import get_deps
                get_deps.zstd_module()     # fresh setup may install its usual wheel; don't use its unbounded reader
                import zstandard
        frame = zstandard.get_frame_parameters(data)
        if frame.content_size not in (expected, zstandard.CONTENTSIZE_UNKNOWN) or frame.window_size > MAX_ASSET:
            raise ValueError('incorrect ASST decompressed size or window')
        out = zstandard.ZstdDecompressor().decompress(data, max_output_size=expected, allow_extra_data=False)
        if len(out) != expected: raise ValueError('incorrect ASST decompressed size')
        return out
    return decompress


def assets(path, unz):
    """The bounded, complete shader asset entries of one local .bea."""
    with open(path, 'rb') as f:
        size = os.fstat(f.fileno()).st_size
        if not 0 < size <= MAX_ARCHIVE: return
        d = f.read(size + 1)
        if len(d) != size: return
    for m in re.finditer(b'ASST', d):
        p = m.start()
        if p + 0x40 > len(d): continue
        csz, usz = struct.unpack_from('<II', d, p + 0x14)
        if d[p + 0x1c:p + 0x28].rstrip(b'\0') not in SHADER_ASSETS: continue
        off, = struct.unpack_from('<Q', d, p + 0x38)
        if not (0 < csz <= MAX_ASSET and 0 < usz <= MAX_ASSET and off <= len(d) - csz): continue
        if off < p + 0x40 and p < off + csz: continue   # the payload cannot overlap its own entry
        try:
            blob = d[off:off + csz] if csz == usz else unz(d[off:off + csz], usz)
        except ImportError: raise  # unavailable local decoder: retry later, don't mark a partial collection done
        except Exception: continue
        if len(blob) == usz: yield blob


def programs(b):
    """(stage, code, c1) of every shader stage in a decompressed shader archive."""
    for m in re.finditer(re.escape(CTL), b):
        c = m.start()
        bn = b.rfind(b'BNSH', 0, c)
        if bn < 0 or len(b) - c < MIN_CONTROL: continue
        for ref in re.compile(re.escape(struct.pack('<Q', c - bn))).finditer(b, bn):
            r = ref.start()
            if r + 24 > len(b): continue
            code_off, code_size, ctl_size = struct.unpack_from('<QII', b, r + 8)
            code_start = bn + code_off
            # Effects can store a larger NVN control section. Check its declared range against this
            # decompressed asset, not a 4 KiB guess. Code and control must be separate complete ranges.
            if not (MIN_CONTROL <= ctl_size <= len(b) - c and code_off >= 4
                    and 0x30 + 96 <= code_size <= len(b) - code_start): continue
            if code_start < c + ctl_size and c < code_start + code_size: continue
            a, e = struct.unpack_from('<II', b, c + 0x700)
            if a > e or e > code_size: continue
            start = code_start + 0x30
            code = b[start:code_start + min(code_size, 0x30 + MAX_CODE)]
            st = SPH_STAGE.get((struct.unpack_from('<I', code)[0] >> 10) & 15)
            if st is None: continue   # compute (no SPH) is not saved by the runtime either
            # Retain only the constant words SWI1 can store. The full declared range was checked above.
            yield st, code, b[code_start + a:code_start + min(e, a + MAX_READS * 4)]


def fnv(b):
    h = 1469598103934665603
    for x in b: h = ((h ^ x) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h


def collect(romfs, say=print, *, install_deps=False):
    arc = os.path.join(romfs, 'Archive')
    names = [f for f in os.listdir(arc) if f.endswith('.bea') and not f.startswith('sound')]
    rank = lambda f: (next((i for i, p in enumerate(ORDER) if f.startswith(p)), len(ORDER)), f)
    unz, seen, out = unzstd(install_deps), set(), []
    for f in sorted(names, key=rank):
        for b in assets(os.path.join(arc, f), unz):
            for st, code, c1 in programs(b):
                k = (st, code)
                if k in seen: continue
                seen.add(k); out.append((st, code, c1))
    say('shader seed: %d shader programs in %d archives' % (len(out), len(names)))
    return out


def variants(st, code):
    """the vertex attribute integer masks to translate a shader with: none, and for a vertex shader also attribute 1
    as unsigned integer (the mesh's vertex format sets it: every non-default state seen in play). Where the shader
    doesn't read attribute 1 both give the same GLSL, and the runtime compiles that once"""
    return (0, 2) if st == 0 else (0,)


def record(st, code, c1, ai=0):
    reads = [(1, o, 1, struct.unpack_from('<I', c1, o)[0]) for o in range(0, min(len(c1), MAX_READS * 4) & ~3, 4)]
    rid = fnv(code) ^ (st << 56) ^ (1 << 55) ^ (ai << 40)   # not the runtime's id: the game saves its own once and that is harmless
    hd = struct.pack('<12I', INPUTS_MAGIC, st, 0, ai, 0, 0, 0, 0, len(reads), len(code), rid & 0xFFFFFFFF, rid >> 32)
    return hd + b''.join(struct.pack('<4I', *r) for r in reads) + code


def _records(f, *, payload=False):
    """Walk complete SWI1 records using the offline runtime's bounds; never seek past a truncated tail."""
    end = os.fstat(f.fileno()).st_size
    while f.tell() < end:
        header = f.read(48)
        if len(header) != 48: raise ValueError('truncated shader input header')
        h = struct.unpack('<12I', header)
        if h[0] != INPUTS_MAGIC or h[1] > 4 or h[2] > 1 or h[8] > MAX_READS or not 96 <= h[9] <= MAX_CODE:
            raise ValueError('invalid shader input header')
        size = h[8] * 16 + h[9]
        if size > end - f.tell(): raise ValueError('truncated shader input body')
        if payload:
            body = f.read(size)
            if len(body) != size: raise ValueError('truncated shader input body')
        else: f.seek(size, os.SEEK_CUR)
        yield (h[10], h[11]), header + body if payload else None


def _lock(f):
    """Serialize launcher seed writers; the OS drops the lock even on a crash. Never delay Play for a lock."""
    try:
        if os.name == 'nt':
            import msvcrt
            f.seek(0); msvcrt.locking(f.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl
            fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except OSError as e:
        if e.errno in (errno.EACCES, errno.EAGAIN, errno.EDEADLK): return False
        raise
    return True


def _discard_marker(mark):
    try: os.unlink(mark)
    except FileNotFoundError: pass


def seed(romfs, game, say=print, *, install_deps=False):
    cache = os.path.join(game, 'shader_cache')
    os.makedirs(cache, exist_ok=True)
    mark = os.path.join(cache, 'seeded_v1')
    inputs = os.path.join(cache, 'shader_inputs_v1.bin')
    with open(os.path.join(cache, '.seeded_v1.lock'), 'a+b') as lock:
        if not _lock(lock):
            say('shader seed: another preparation is in progress'); return
        try:
            with open(inputs, 'rb') as f: ids = {rid for rid, _ in _records(f)}
        except FileNotFoundError: ids = set()
        except ValueError as e:
            _discard_marker(mark)
            say('shader seed skipped: %s; existing inputs left untouched' % e); return
        try:
            with open(mark, 'rb') as f: n = int(f.read(32))
        except (FileNotFoundError, ValueError): n = 0
        if 0 < n <= len(ids): return
        _discard_marker(mark)  # legacy zero, orphan or incomplete installation: no successful seed yet
        if romfs is None: return
        progs = collect(romfs, say, install_deps=install_deps)
        if not progs:
            say('shader seed: no programs found; will retry'); return

        # Finish generating first. Never replace player recordings, even if the runtime created
        # them while collect() was reading the archives. A lost marker must not duplicate inputs.
        staged = tempfile.NamedTemporaryFile(dir=cache, prefix='.seed-', delete=False)
        tmp = staged.name
        try:
            with staged:
                for st, code, c1 in progs:
                    for ai in variants(st, code): staged.write(record(st, code, c1, ai))
                staged.flush(); os.fsync(staged.fileno()); staged.seek(0)
                wanted = {rid for rid, _ in _records(staged)}
            if not wanted: return
            try:
                if os.name == 'nt': os.rename(tmp, inputs)  # unlike POSIX rename, fails if destination exists
                else: os.link(tmp, inputs)
            except OSError as e:
                # FAT/exFAT on POSIX may have no hard links; append still never replaces a player's file.
                if e.errno not in (errno.EEXIST, errno.EOPNOTSUPP, errno.EPERM, errno.ENOSYS): raise
                try:
                    with open(inputs, 'rb') as f: ids = {rid for rid, _ in _records(f)}
                except FileNotFoundError: ids = set()
                if not wanted <= ids:
                    with open(tmp, 'rb') as staged, open(inputs, 'ab', buffering=0) as dest:
                        for rid, data in _records(staged, payload=True):
                            if rid not in ids:
                                if dest.write(data) != len(data): raise OSError('short shader input write')
                                ids.add(rid)
                        os.fsync(dest.fileno())
            with open(inputs, 'rb') as f:
                if not wanted <= {rid for rid, _ in _records(f)}: raise ValueError('shader inputs changed; retry')
            with open(mark, 'w') as f: f.write('%d\n' % len(wanted))
            say('shader seed: %d records for the runtime to precompile' % len(wanted))
        finally:
            try: os.unlink(tmp)
            except FileNotFoundError: pass


def check(romfs, inputs):
    """how many records of a played inputs file the seed has (same code start, same c1 words for every read)"""
    d = open(inputs, 'rb').read(); recs = []; i = 0
    while i + 48 <= len(d):
        hd = struct.unpack_from('<12I', d, i)
        if hd[0] != INPUTS_MAGIC: break
        n, l = hd[8], hd[9]
        reads = [struct.unpack_from('<4I', d, i + 48 + 16 * k) for k in range(n)]; i += 48 + 16 * n
        recs.append((hd, reads, d[i:i + l])); i += l
    by = {}
    for st, code, c1 in collect(romfs): by.setdefault((st, code[:64]), []).append((code, c1))
    hit = same_state = 0
    for hd, reads, code in recs:
        for sc, c1 in by.get((hd[1], code[:64]), []):
            if sc[:len(code)] == code and all(r[0] == 1 and r[1] + 4 <= len(c1) and r[3] == struct.unpack_from('<I', c1, r[1])[0]
                                             for r in reads if r[2]):
                hit += 1; same_state += not hd[2] and not any(hd[4:8]) and hd[3] in variants(hd[1], sc); break
    print('played records: %d, in the seed: %d (%d of them with a draw state the seed translates)' % (len(recs), hit, same_state))


def selftest():
    """a made-up BNSH (no game data): one fragment shader whose control section points at 8 bytes of c1"""
    sph = struct.pack('<I', 5 << 10) + bytes(0x4c)                 # SPH shader type 5 = pixel
    area = bytes(0x30) + sph + b'' * 0x60 + struct.pack('<2I', 368, 656)
    ctl = bytearray(0x880); ctl[:8] = CTL; struct.pack_into('<II', ctl, 0x700, len(area) - 8, len(area))
    b = bytearray(b'BNSH' + bytes(0x3c))                            # BNSH at 0
    cref = len(b); b += struct.pack('<QQII', 0x100, 0x1000, len(area), len(ctl))
    b += bytes(0x100 - len(b)); b += ctl; b += bytes(0x1000 - len(b)); b += area
    got = list(programs(bytes(b)))
    assert got == [(4, area[0x30:], struct.pack('<2I', 368, 656))], got
    r = record(*got[0])
    hd = struct.unpack_from('<12I', r)
    assert hd[0] == INPUTS_MAGIC and hd[1] == 4 and hd[8] == 2 and hd[9] == len(area) - 0x30
    assert struct.unpack_from('<4I', r, 48 + 16) == (1, 4, 1, 656) and r.endswith(area[0x30:])
    assert variants(0, b'') == (0, 2) and variants(4, b'') == (0,)
    print('shader_seed self-test ok')


if __name__ == '__main__':
    if sys.argv[1:] == ['--selftest']: selftest()
    elif len(sys.argv) == 4 and sys.argv[2] == '--check': check(sys.argv[1], sys.argv[3])
    elif len(sys.argv) == 3: seed(sys.argv[1], sys.argv[2])
    else: raise SystemExit(__doc__ or 'usage: shader_seed.py <romfs> <game folder> | <romfs> --check <inputs>')
