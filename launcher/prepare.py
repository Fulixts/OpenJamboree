# OpenJamboree - Recomp Launcher setup step (the "prepare" in recomplauncher.json).
# Builds Super Mario Party Jamboree on the player's PC from THEIR OWN dump:
#   base game .nsp + update 2.3.0 .nsp + their own prod.keys.
# Nothing from Nintendo is in this release or downloaded by it. The keys and the game never leave the PC.
#
#   python launcher/prepare.py --keys prod.keys --base base.nsp --update update.nsp [--data <folder for the unpacked dump>]
# Add --precompile-shaders (or set SWR_SETUP_PRECOMPILE_SHADERS=1) to warm the local driver during setup.
# After installation, "python launcher/prepare.py --precompile-shaders" retries just this optional step.
#
# Windows, Linux and Apple Silicon macOS. The launcher passes --data={data}; by hand it defaults to ./data.
# Prints "progress <0..1> <text>" lines for the launcher. Exit 0 = the game is ready. On a failure the reason comes
# just before the issue link below (the launcher shows the last 10 lines). Everything printed, its tools' output included, also goes
# to games/setup.log, the launcher's logs folder, so a player's report of a failed setup carries it (bug 55).
# A failure ends with a prefilled GitHub issue link built from that log, scrubbed (report_issue.py, bug 62).
import argparse, datetime, hashlib, json, mmap, os, platform, re, shutil, struct, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))   # the release folder ({install})
GAME = 'SuperMarioPartyJamboree'
TITLE, PATCH = '0100965017338000', '0100965017338800'
UPDATE_VERSION, UPDATE_NAME = 458752, '2.3.0'
# exefs/main of each game version this port is known to build: a backstop after unpacking
KNOWN_MAIN = {
    'c84556140322105b8c705feef3dbf5bde2ccb8556fb96687e2c6fe4837db82fb': '2.3.0',
}
# bump when a release changes what the build makes (runtime, recompiler, extras): the next run rebuilds
BUILD_VERSION = 5
PY = sys.executable
PRECOMPILE_PROTOCOL = b'SWR_PRECOMPILE_PROTOCOL_1'
PRECOMPILE_TIMEOUT = 300  # seconds; normal setup must not depend on a working graphics driver
PRECOMPILE_CODES = {'ready': 0, 'skipped': 2, 'partial': 3}


def progress(f, text):
    print('progress %.2f %s' % (f, text), flush=True)


LOG = None   # games/setup.log once start_log ran
LAST_ERROR = ''


def fail(msg):
    global LAST_ERROR
    LAST_ERROR = msg
    print(msg, flush=True)
    raise SystemExit(1)


class Tee:
    """stdout/stderr that also write to games/setup.log"""
    def __init__(self, out, log): self.out, self.log = out, log
    def write(self, s): self.out.write(s); self.log.write(s); return len(s)
    def flush(self): self.out.flush(); self.log.flush()
    def __getattr__(self, name): return getattr(self.out, name)


def start_log():
    games = os.path.join(HERE, 'games')
    os.makedirs(games, exist_ok=True)
    for s in (sys.stdout, sys.stderr):   # a tool's odd character must not stop the setup on a cp1252 console
        try: s.reconfigure(errors='replace')
        except AttributeError: pass
    global LOG
    LOG = os.path.join(games, 'setup.log')
    log = open(LOG, 'w', encoding='utf-8', errors='replace')
    sys.stdout, sys.stderr = Tee(sys.stdout, log), Tee(sys.stderr, log)
    print('OpenJamboree setup %s, %s, %s, Python %s' % (datetime.datetime.now().isoformat(' ', 'seconds'),
          platform.platform(), platform.machine(), platform.python_version()), flush=True)
    try:
        u = shutil.disk_usage(HERE)
        print('disk: %.1f GB free of %.1f GB at %s' % (u.free / 1e9, u.total / 1e9, HERE), flush=True)
    except OSError: pass


def compile_progress(line):
    """Map real compiler milestones to the setup phase; ignore unrelated tool output."""
    msg = line.strip()
    if msg == 'Analyzing the code...':
        progress(0.45, 'Analyzing game code')
        return
    m = re.fullmatch(r'C generated: (\d+)/(\d+) chunks \(\d+s\)', msg)
    if m:
        done, total = map(int, m.groups())
        if 0 <= done <= total and total:
            progress(0.45 + 0.05 * done / total, 'Generating game code: %d/%d chunks' % (done, total))
        return
    m = re.fullmatch(r'compiled (\d+)/(\d+) \(\d+s\)', msg)
    if m:
        done, total = map(int, m.groups())
        if 0 <= done <= total and total:
            progress(0.50 + 0.40 * done / total, 'Compiling game code: %d/%d files' % (done, total))
    elif re.fullmatch(r'Linking .+ \.\.\.', line.strip()):
        progress(0.92, 'Linking compiled game code')


def setup_compiler():
    # setup.py --deps-only provisioned this particular GCC. PATH may have an LLVM-MinGW
    # driver with the same target-prefixed name but libc++ rather than the archive's GNU ABI.
    if os.name == 'nt':
        return os.path.join(HERE, 'gcc', 'Library', 'bin', 'x86_64-w64-mingw32-gcc.exe')
    return 'clang' if sys.platform == 'darwin' else 'gcc'


def run_logged(args, on_line=None):
    """run a tool with its output passed through line by line (so it reaches setup.log too); returns its exit code"""
    with subprocess.Popen(args, cwd=HERE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                          errors='replace', bufsize=1) as p:
        for line in p.stdout:
            sys.stdout.write(line); sys.stdout.flush()
            if on_line: on_line(line)
        return p.wait()


def run(args, what, on_line=None):
    r = run_logged(args, on_line)
    if r: fail('%s failed (exit %d). The lines above say why.' % (what, r))


# nsp_extract's exit codes (tools/nsp_extract/Program.cs) as advice for the player
UNPACK_ERRORS = {
    3: 'Unpacking the game failed: your prod.keys cannot decrypt it. Dump prod.keys again from your Switch after '
       'updating its firmware to at least the version the game update needs.',
    5: 'Unpacking the game failed: the disk is full. It needs about 5 GB free next to the game, plus room for the build.',
    6: 'Unpacking the game failed: the .nsp looks damaged or incomplete. Dump the game and its update again, or copy '
       'them again if they came from another disk.',
    7: 'Unpacking the game failed: no permission to read the .nsp files or to write the game folder. Move them out '
       'of protected folders (Program Files, OneDrive) and try again.',
}


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for b in iter(lambda: f.read(1 << 20), b''): h.update(b)
    return h.hexdigest()


def stamp(*paths):
    """cheap identity of the picked files: name, size, modified time"""
    return [[os.path.basename(p), os.path.getsize(p), int(os.path.getmtime(p))] for p in paths]


def runtime_stamp():
    """hash of the runtime's C sources: a release that only changes the runtime (no BUILD_VERSION bump) still rebuilds it.
    Sources only: setup.py builds libraries (.a) into runtime/ after this runs, which would change the hash every time"""
    h = hashlib.sha256()
    for d, dirs, files in sorted(os.walk(os.path.join(HERE, 'runtime'))):
        dirs.sort()
        for f in sorted(f for f in files if f.endswith(('.c', '.h', '.cpp', '.hpp', '.inc'))):
            p = os.path.join(d, f)
            h.update(os.path.relpath(p, HERE).replace(os.sep, '/').encode() + b'\0')
            with open(p, 'rb') as fh: h.update(hashlib.sha256(fh.read()).digest())
    return h.hexdigest()


def nsp_extract_path():
    """the release's extractor (tools/nsp_extract.exe on Windows, tools/nsp_extract/out/nsp_extract elsewhere, since
    tools/nsp_extract is its source folder), or one built in a source checkout; None if there is none (CI checks this)"""
    exe = 'nsp_extract.exe' if os.name == 'nt' else 'nsp_extract'
    for p in (os.path.join(HERE, 'tools', exe), os.path.join(HERE, 'tools', 'nsp_extract', 'out', exe)):
        if os.path.isfile(p): return p
    return None


def nsp_extract():
    """the release ships the extractor; a source checkout builds it once with the .NET SDK"""
    p = nsp_extract_path()
    if p: return p
    exe = 'nsp_extract.exe' if os.name == 'nt' else 'nsp_extract'
    dotnet = shutil.which('dotnet')
    if not dotnet: fail('tools/%s is missing: use a release package, or install the .NET 10 SDK to build it' % exe)
    rid = 'win-x64' if os.name == 'nt' else 'osx-arm64' if sys.platform == 'darwin' else 'linux-x64'
    run([dotnet, 'publish', os.path.join(HERE, 'tools', 'nsp_extract'), '-c', 'Release', '-r', rid,
         '-o', os.path.join(HERE, 'tools', 'nsp_extract', 'out')], 'Building nsp_extract')
    return os.path.join(HERE, 'tools', 'nsp_extract', 'out', exe)


def nsp_meta(tool, keys, nsp):
    """(title id, version, type) from the NSP's content meta, in seconds"""
    p = subprocess.run([tool, '--info', keys, nsp], capture_output=True, text=True, errors='replace')
    print('nsp_extract --info %s: exit %d %s' % (os.path.basename(nsp), p.returncode, (p.stdout + p.stderr).strip()[-300:]), flush=True)
    if p.returncode == 3: fail("Your prod.keys can't open %s. Dump prod.keys again from your Switch, after updating "
                               "its firmware to the one the game needs." % os.path.basename(nsp))
    for line in p.stdout.splitlines():
        if line.startswith('meta '):
            _, tid, ver, kind = line.split()
            return tid.lower(), int(ver), kind
    fail('%s is not a Switch game package that can be read (%s).' % (os.path.basename(nsp), (p.stderr or p.stdout).strip()[-200:]))


def check_inputs(tool, keys, base, update):
    # Log before the synchronous reader runs: its exit status tells us nothing while it is still busy.
    print('setup: reading base package metadata (--info)', flush=True)
    b = nsp_meta(tool, keys, base)
    print('setup: reading update package metadata (--info)', flush=True)
    u = nsp_meta(tool, keys, update)
    if b[0] == PATCH and u[0] == TITLE:
        fail('The base game and the update are swapped: pick the base game .nsp first and the update second.')
    if b[0] == PATCH: fail('The file picked as the base game is the update (%s). Pick the base game .nsp.' % PATCH)
    if b[0] != TITLE: fail('The base game .nsp is another game (title %s). Pick Super Mario Party Jamboree (%s).' % (b[0], TITLE))
    if u[0] == TITLE: fail('The file picked as the update is the base game. Pick the update %s .nsp.' % UPDATE_NAME)
    if u[0] != PATCH: fail('The update .nsp is not a Super Mario Party Jamboree update (title %s).' % u[0])
    if u[1] != UPDATE_VERSION:
        fail('Your update is version v%d. OpenJamboree needs %s (v%d): update the game on your Switch to %s and dump '
             'the update again.' % (u[1], UPDATE_NAME, UPDATE_VERSION, UPDATE_NAME))
    print('copy checked: base %s v%d, update %s v%d (%s)' % (b[0], b[1], u[0], u[1], UPDATE_NAME), flush=True)


def verify_extraction(root, expected=None):
    import dump_state
    why = dump_state.problem(root, TITLE, for_build=True)
    if why: fail('The extracted game data is incomplete: %s. Setup is not ready.' % why)
    h = sha256(os.path.join(root, 'exefs', 'main'))
    if h not in KNOWN_MAIN or (expected and h != expected):
        fail('The unpacked game code does not match the supported %s build (exefs/main %s).' % (UPDATE_NAME, h[:16]))
    return h


def reuse_installed_dump(games, managed, expected, extract):
    """Existing binaries are current. Restore only data from the verified inputs; don't invoke the compiler."""
    from pathlib import Path
    import dump_state
    games, managed = Path(games), Path(managed).absolute()
    ini = games / (GAME + '.ini')
    before = dump_state.read_ini(ini)
    linked = dump_state.configured(before)
    default = games / (GAME + '_data')
    def matches(root):
        return not dump_state.problem(root, TITLE) and sha256(root / 'exefs' / 'main') == expected
    if linked and matches(games / linked): return str(games / linked)
    if matches(default):
        if not linked: return str(default)
        root, value = default, ''  # clear an unusable link to select the valid runtime fallback
    else:
        root, value = managed, str(managed)
        if not matches(root):
            # Keep the build identity so another repair can reuse it after an interrupted extraction.
            # The release done file, not the user's saves or binaries, is invalidated.
            mark_release(games, '')
            progress(0.08, 'Restoring missing game data (no code rebuild)')
            backup = dump_state.repair(root, extract, lambda p: verify_extraction(p, expected), matches)
            if backup: print('Previous extracted data preserved in %s' % backup, flush=True)
        if linked and os.path.normcase(os.path.abspath(games / linked)) == os.path.normcase(str(managed)):
            return str(root)
    mark_release(games, '')
    dump_state.relink(ini, before, value)
    print('Updated the game data link; other settings and saves were not changed.', flush=True)
    return str(root)


def mark_release(games, release):
    """leave only this package's release-<v>.txt (the launcher's done file for this version)"""
    for f in os.listdir(games):
        if f.startswith('release-') and f.endswith('.txt'): os.remove(os.path.join(games, f))
    if release:
        with open(os.path.join(games, 'release-%s.txt' % release), 'w') as f: f.write(release)


def seed_inputs(games, data=None, *, install_deps=False, active_dump=None):
    """Retry from exactly the supplied setup data root, or the dump linked/stored by this installation."""
    try:
        if active_dump is not None:
            roots = [active_dump]
        elif data is not None:
            roots = [os.path.join(data, 'dump')]
        else:
            linked = ''
            try:
                with open(os.path.join(games, GAME + '.ini'), encoding='utf-8-sig', errors='replace') as f:
                    for line in f:
                        key, sep, value = line.partition('=')
                        if sep and key.strip() == 'game_dump': linked = value.strip()
            except FileNotFoundError: pass
            roots = ([os.path.join(games, linked)] if linked else []) + [os.path.join(games, GAME + '_data'),
                        os.path.join(HERE, 'data', 'dump')]
        for root in roots:
            # No searching user directories, remote shares or shader downloads.
            if root.replace('\\', '/').startswith('//') or '://' in root: continue
            romfs = os.path.join(root, 'romfs')
            if os.path.isdir(os.path.join(romfs, 'Archive')): break
        else:
            print('shader seed: no local romfs/Archive at the configured location; using any saved inputs', flush=True)
            if not os.path.isdir(os.path.join(games, 'shader_cache')): return
            romfs = None  # still invalidate an orphan marker in an older installation
        if romfs: progress(0.97, "Listing the game's shaders for precompiling")
        tools = os.path.join(HERE, 'tools')
        if tools not in sys.path: sys.path.insert(0, tools)
        import shader_seed
        shader_seed.seed(romfs, games, install_deps=install_deps)
    except Exception as e:  # a missing decoder, unreadable archive or busy cache must never prevent Play
        print('shader seed skipped: %s' % e, flush=True)


def macos_precompile_image(image):
    """Read the thin arm64 executable made by switchrecomp; never run an image to identify it.

    The CLI's switch and printed marker live in __TEXT,__cstring. Ignore tags in debug data, signatures,
    overlays or a different slice/platform. Offsets/layouts below are from mach-o/loader.h.
    """
    if len(image) < 32: return False
    magic, cpu, subtype, kind, count, size = struct.unpack_from('<6I', image)
    if (magic, cpu, subtype, kind) != (0xfeedfacf, 0x0100000c, 0, 2): return False  # arm64 MH_EXECUTE
    at, end = 32, 32 + size
    if end > len(image) or size > 1 << 20 or count > size // 8: return False
    mac, entry, text, strings = False, None, None, None
    for _ in range(count):
        if at + 8 > end: return False
        cmd, n = struct.unpack_from('<2I', image, at)
        if n < 8 or n % 8 or at + n > end: return False
        if cmd == 0x32:  # LC_BUILD_VERSION
            if n < 24 or mac: return False
            platform_id, _, _, tools = struct.unpack_from('<4I', image, at + 8)
            if platform_id != 1 or n != 24 + 8 * tools: return False  # PLATFORM_MACOS
            mac = True
        elif cmd == 0x80000028:  # LC_MAIN (entry_point_command)
            if n != 24 or entry is not None: return False
            entry, = struct.unpack_from('<Q', image, at + 8)
        elif cmd == 0x19:  # LC_SEGMENT_64, then nsects instances of section_64
            if n < 72: return False
            name, vm, _, off, length, _, prot, sections, _ = struct.unpack_from('<16s4Q4I', image, at + 8)
            if n != 72 + 80 * sections or off + length > len(image): return False
            if name == b'__TEXT'.ljust(16, b'\0'):
                if off != 0 or not prot & 4: return False
                for s in range(at + 72, at + n, 80):
                    sect, seg, addr, length_s, offset = struct.unpack_from('<16s16s2QI', image, s)
                    if seg != name or offset < end or offset + length_s > length or addr != vm + offset: return False
                    flags, = struct.unpack_from('<I', image, s + 64)
                    if sect == b'__text'.ljust(16, b'\0') and flags & 0x80000000:
                        if text is not None: return False
                        text = (offset, offset + length_s)
                    elif sect == b'__cstring'.ljust(16, b'\0') and flags & 0xff == 2:  # S_CSTRING_LITERALS
                        if strings is not None: return False
                        strings = (offset, offset + length_s)
        at += n
    if at != end or not mac or not text or not strings or entry is None or not text[0] <= entry < text[1]:
        return False
    start, stop = strings
    def has_literal(string):
        marker = string + b'\0'
        return ((stop - start >= len(marker) and image[start:start + len(marker)] == marker) or
                image.find(b'\0' + marker, start, stop) >= 0)
    return has_literal(PRECOMPILE_PROTOCOL) and has_literal(b'--precompile-shaders')


def supports_precompile(exe):
    """Old runtimes ignore unknown flags and start playing. Never execute one to probe it."""
    with open(exe, 'rb') as f:
        if os.fstat(f.fileno()).st_size < 64: return False
        with mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as image:
            if sys.platform == 'darwin':
                return platform.machine() == 'arm64' and macos_precompile_image(image)
            if os.name == 'nt':
                pe = int.from_bytes(image[60:64], 'little')
                if image[:2] != b'MZ' or image[pe:pe+4] != b'PE\0\0': return False
            elif not sys.platform.startswith('linux') or image[:4] != b'\x7fELF': return False
            return image.find(PRECOMPILE_PROTOCOL) >= 0


def precompile_result(exe, games):
    if not os.path.isfile(exe): return 'skipped', 'not_installed'
    if not supports_precompile(exe): return 'skipped', 'unsupported_runtime'
    # Keep verbose driver output off the pipe and out of RAM. Only the terminal record and the
    # matching exit code can attest to success, not an earlier progress message or exit 0 alone.
    with tempfile.TemporaryFile() as log:
        p = subprocess.run([exe, '--precompile-shaders'], cwd=games, stdin=subprocess.DEVNULL,
                           stdout=log, stderr=subprocess.STDOUT, timeout=PRECOMPILE_TIMEOUT)
        log.seek(max(0, log.tell() - 4096))
        lines = log.read().rstrip().splitlines()
    m = re.fullmatch(rb'SWR_PRECOMPILE status=(ready|skipped|partial) reason=([A-Za-z0-9_.-]+)(?: [^\r\n]*)?',
                     lines[-1] if lines else b'')
    if m and PRECOMPILE_CODES[m[1].decode()] == p.returncode:
        return m[1].decode(), m[2].decode()
    return 'partial', 'unexpected_result_exit_%d' % p.returncode


def precompile_shaders(exe, games):
    progress(0.99, 'Preparing shaders locally (optional, up to %d seconds)' % PRECOMPILE_TIMEOUT)
    try: status, reason = precompile_result(exe, games)
    except subprocess.TimeoutExpired: status, reason = 'partial', 'timeout'
    except OSError as e:
        print('Shader preparation: %s' % e, flush=True)
        status, reason = 'skipped', 'io_error'
    print('Shader preparation: %s (%s).' % (status, reason), flush=True)
    # History only, never a cache-validity or launcher done flag. A new request always rechecks
    # the installed runtime and current driver. Never remove any player inputs, cache or saves.
    if os.path.isdir(games):
        tmp = None
        try:
            with tempfile.NamedTemporaryFile(mode='w', dir=games, delete=False) as f:
                tmp = f.name
                json.dump({'status': status, 'reason': reason, 'finished_utc': datetime.datetime.now(
                    datetime.timezone.utc).isoformat()}, f)
            os.replace(tmp, os.path.join(games, 'openjamboree_shader_attempt.json'))
            tmp = None
        except OSError as e: print('Could not save shader preparation status: %s' % e, flush=True)
        finally:
            if tmp:
                try: os.remove(tmp)
                except OSError: pass
    return PRECOMPILE_CODES[status]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--keys')
    ap.add_argument('--base')
    ap.add_argument('--update')
    ap.add_argument('--precompile-shaders', action='store_true',
                    help='prepare driver shaders locally; omit all three input files to retry on an installed game')
    ap.add_argument('--data', help='setup data folder containing dump/ (default: the installation data folder)')
    # the package's version (make_release stamps it into recomplauncher.json): its release-<v>.txt is a 'done' file,
    # so after an update the launcher runs this step again instead of playing the old build (bug 45)
    ap.add_argument('--release', default='')
    a = ap.parse_args()
    games = os.path.join(HERE, 'games')
    exe = os.path.join(games, GAME + ('.exe' if os.name == 'nt' else ''))
    if a.precompile_shaders and not any((a.keys, a.base, a.update)):
        if os.path.isfile(exe): seed_inputs(games, a.data)
        raise SystemExit(precompile_shaders(exe, games))
    if not all((a.keys, a.base, a.update)): ap.error('setup requires --keys, --base and --update')
    launcher = os.path.dirname(os.path.abspath(__file__))
    if launcher not in sys.path: sys.path.insert(0, launcher)  # isolated/embedded Python
    if a.data is None: a.data = os.path.join(HERE, 'data')
    warm = a.precompile_shaders or os.environ.get('SWR_SETUP_PRECOMPILE_SHADERS') == '1'
    start_log()
    print('args: release=%s data=%s base=%s update=%s' % (a.release, a.data, a.base, a.update), flush=True)
    for what, p in (('prod.keys', a.keys), ('base game', a.base), ('update', a.update)):
        if not os.path.isfile(p): fail('The %s file is missing: %s' % (what, p))

    dump = os.path.join(a.data, 'dump')
    marker = os.path.join(games, 'openjamboree_build.json')
    inputs = stamp(a.base, a.update)
    runtime = runtime_stamp()
    lib_ext = '.dll' if os.name == 'nt' else '.dylib' if sys.platform == 'darwin' else '.so'
    built = [exe, os.path.join(games, GAME + '_code' + lib_ext)]

    # 0) the right files, before anything slow
    progress(0.01, 'Checking your copy of the game')
    print('setup: preparing the game package reader', flush=True)
    tool = nsp_extract()
    check_inputs(tool, a.keys, a.base, a.update)

    def extract(out):
        r = run_logged([tool, a.keys, a.base, a.update, out])
        if r: fail(UNPACK_ERRORS.get(r, 'Unpacking the game failed (exit %d). The lines above say why.' % r)
                   + ' Report it with games/setup.log.')

    old = {}
    if os.path.isfile(marker):
        try:
            with open(marker) as f: old = json.load(f)
        except ValueError: old = {}
    if (old.get('inputs') == inputs and old.get('build') == BUILD_VERSION and old.get('runtime') == runtime
            and old.get('main_sha256') in KNOWN_MAIN
            and all(os.path.isfile(f) for f in built)):
        try: active_dump = reuse_installed_dump(games, dump, old['main_sha256'], extract)
        except (OSError, UnicodeError) as e:
            mark_release(games, '')
            fail('Could not restore the installed game data or its link. Close the game and retry: %s' % e)
        if old.get('release') != a.release:
            old['release'] = a.release
            with open(marker + '.tmp', 'w') as f: json.dump(old, f, indent=1)
            os.replace(marker + '.tmp', marker)
        seed_inputs(games, active_dump=active_dump)
        if warm: precompile_shaders(exe, games)
        mark_release(games, a.release)
        progress(1.0, 'Already built'); return
    if os.path.isfile(marker): os.remove(marker)

    # 1) compiler and libraries for this OS (setup.py: GCC from conda-forge on Windows, the system's on Linux)
    progress(0.03, 'Getting the compiler (once)')
    run([PY, '-u', os.path.join(HERE, 'setup.py'), '--deps-only'], 'Getting the compiler')

    # 2) unpack the user's dump (skipped when the same files were already unpacked)
    import dump_state
    if old.get('inputs') != inputs or dump_state.problem(dump, TITLE, for_build=True):
        progress(0.08, 'Unpacking your game (about 5 GB, a few minutes)')
        if old.get('inputs') == inputs and os.path.lexists(dump):
            backup = dump_state.repair(dump, extract, verify_extraction)
            if backup: print('Previous extracted data preserved in %s' % backup, flush=True)
        else: extract(dump)

    # 3) backstop: the unpacked code is the one this port knows
    h = verify_extraction(dump)
    ver = KNOWN_MAIN[h]

    # 4) runtime + game code (GCC, several minutes the first time; reused when nothing changed)
    progress(0.35, 'Building the runtime')
    cc = ['--cc', setup_compiler()]
    run([PY, '-u', os.path.join(HERE, 'switchrecomp.py'), '--build-runtime'] + cc, 'Building the runtime')
    progress(0.45, 'Recompiling the game code (10 to 30 minutes the first time)')
    os.makedirs(games, exist_ok=True)
    run([PY, '-u', os.path.join(HERE, 'switchrecomp.py'), dump, '--link', '-o', GAME, '--outdir', games] + cc,
        'Recompiling the game', compile_progress)
    for f in built:
        if not os.path.isfile(f): fail('The build left no %s.' % os.path.basename(f))

    # 5) extras: PlayStation/Xbox pads (SDL3.dll next to the game) and the 1 second opening for skip_intro,
    #    cut from the player's own movie (the menu's "Pular o vídeo de abertura" switches between the two)
    progress(0.95, 'Pads and the short opening movie')
    sdl = os.path.join(HERE, 'tools', 'SDL3.dll')
    if os.name == 'nt' and os.path.isfile(sdl): shutil.copy2(sdl, os.path.join(games, 'SDL3.dll'))
    movie = os.path.join(dump, 'romfs', 'movie', 'flow', 'op', 'movie', 'bq_op.mp4')
    short = os.path.join(games, GAME + '_overlay', 'skip_intro', 'movie', 'flow', 'op', 'movie', 'bq_op.mp4')
    if os.path.isfile(movie):
        os.makedirs(os.path.dirname(short), exist_ok=True)
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        import trim_intro
        trim_intro.trim(movie, short, 60)

    # 6) the game's shader programs, read from the player's dump, for the runtime to precompile (bug 52)
    seed_inputs(games, a.data, install_deps=True)
    if warm: precompile_shaders(exe, games)
    tmp = marker + '.tmp'
    with open(tmp, 'w') as f: json.dump({'inputs': inputs, 'main_sha256': h, 'version': ver, 'build': BUILD_VERSION, 'runtime': runtime, 'release': a.release}, f, indent=1)
    os.replace(tmp, marker)
    mark_release(games, a.release)
    progress(1.0, 'Ready')


def offer_issue():
    """a failed setup: the GitHub issue link as the last lines (the launcher shows them); by hand, y/N opens it"""
    if not LOG: return
    try:
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        import report_issue
        sys.stdout.flush()
        url = report_issue.report(LOG, 'Setup failed: ' + LAST_ERROR if LAST_ERROR else None)
        print('To report this, open this link (a prefilled GitHub issue; nothing is sent until you press Submit) and '
              'drag games/setup.log into it:\n' + url, flush=True)
        if sys.stdin and sys.stdin.isatty() and input('Open it in your browser now? [y/N] ').strip().lower() in ('y', 'yes'):
            report_issue.open_report(url, LOG)
    except EOFError: print(flush=True)   # stdin looked like a console but had nothing (Git Bash)
    except Exception as e: print('no issue link: %s' % e, flush=True)


if __name__ == '__main__':
    try: main()
    except SystemExit as e:
        if e.code: offer_issue()
        raise
    except BaseException as e:   # a Python error: its traceback goes to setup.log too, last line kept for the launcher
        import traceback; traceback.print_exc(); sys.stdout.flush(); sys.stderr.flush()
        LAST_ERROR = LAST_ERROR or '%s: %s' % (type(e).__name__, e)
        offer_issue(); raise SystemExit(1)
