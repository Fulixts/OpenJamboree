#!/usr/bin/env python3
# SwitchRecomp - Copyright 2026 MZ Labs
# Licensed under the GNU Affero General Public License v3.0, see LICENSE.txt and NOTICE.txt.
# Forks and derived works have to keep the credit to SwitchRecomp by MZ Labs and the startup screen.
"""
SwitchRecomp: static recompiler for Switch games, AArch64 -> C -> native.

The game code is translated to C ahead of time (plus a fallback interpreter built from the same
instruction templates). The runtime provides HLE kernel/services and a GL renderer for the GPU.

Usage:
  python switchrecomp.py GAME_FOLDER                   (with exefs/ and romfs/ from hactool)
  python switchrecomp.py game.nro                      (homebrew)
  python switchrecomp.py FOLDER -o Game --cc gcc -O 2 --jobs 8

Output (next to the executable):
  Game.exe             runtime (Windows) or Game (Linux, macOS)
  Game_code.dll/.so/.dylib  the game code already translated to native
  Game_data/           exefs + romfs + save data
  Game.ini             options

LEGAL: does not include or download games, keys or firmware. Use your own copy.
"""
import argparse, os, sys, shutil, subprocess, time, hashlib, filecmp, re, struct, threading, errno, json, platform, tempfile
from contextlib import contextmanager
from concurrent.futures import ThreadPoolExecutor, as_completed

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import nxloader, codegen

RT = os.path.join(HERE, 'runtime')
RUNTIME_SRC = ['plat', 'mem', 'kernel', 'ipc', 'svc_core', 'audio', 'svc_hid', 'svc_fs', 'svc_vi', 'nvdrv', 'svc_ns2', 'sm86', 'gpu', 'gpu_engines',
               'gpu_3d', 'loader', 'main', 'nvn_hook', 'nvn_glue', 'lan']
ABI = 2   # 2: RtAPI.tune (live settings in the code)
MAC = sys.platform == 'darwin'   # macOS builds only for itself: no cross target
# portable compilers next to us: tcc\, the GCC package (gcc\), w64devkit
CC_DIRS = [os.path.join(HERE, *d) for d in (('tcc',), ('tools', 'tcc'), ('gcc', 'bin'), ('gcc', 'Library', 'bin'),
                                             ('w64devkit', 'bin'))]



def replace_retry(tmp, dst):
    """os.replace that waits out Windows locks: antivirus or the search indexer often hold a file
    that was just written for a moment, and a rename then fails with WinError 32"""
    import time
    for k in range(40):
        try:
            os.replace(tmp, dst); return
        except PermissionError:
            if k == 39: raise
            time.sleep(0.25 * (1 + k // 8))

def find_cc(pref=None, target_win=False):
    exe = '.exe' if sys.platform.startswith('win') else ''

    def look(c):
        p = shutil.which(c) or (c if os.path.isfile(c) else None)
        for d in CC_DIRS:
            if p: break
            q = os.path.join(d, c + exe)
            if os.path.isfile(q): p = q
        return p
    if pref:
        # an explicit --cc must not silently turn into another compiler
        return look(pref)
    if target_win:
        # windows: prefer the bundled tcc\, builds in seconds
        cands = (['tcc'] if exe else []) + ['x86_64-w64-mingw32-gcc', 'gcc', 'clang', 'tcc']
    else:
        cands = ['x86_64-conda-linux-gnu-gcc', 'gcc', 'clang', 'cc', 'tcc']   # the first is setup.py's GCC (gcc/bin)
    for c in cands:
        p = look(c)
        if p: return p
    return None


def is_tcc(cc): return 'tcc' in os.path.basename(cc).lower()


def tcc_b(cc):
    # bundled tcc keeps include\ and lib\ next to the exe
    d = os.path.dirname(os.path.abspath(cc))
    return ['-B', d] if os.path.isdir(os.path.join(d, 'include')) else []


def cc_env(cc):
    # a portable gcc runs cc1/as/ld from its own folder and needs its DLLs on PATH
    d = os.path.dirname(os.path.abspath(cc))
    return dict(os.environ, PATH=d + os.pathsep + os.environ.get('PATH', ''))


def run_cc(cmd, cc, **kw):
    # compilers print in the console code page: never let a decode error hide the real message
    kw.setdefault('env', cc_env(cc))
    r = subprocess.run(cmd, capture_output=True, text=True, errors='replace', **kw)
    return (r.stderr or r.stdout or 'exit code %d' % r.returncode) if r.returncode else None


# ======================================================================= codegen
def write_if_changed(p, text):
    # don't touch unchanged files so make-style reuse of the .o works
    try:
        with open(p, 'r', encoding='utf-8') as fi:
            if fi.read() == text: return False
    except (OSError, UnicodeDecodeError):
        pass
    with open(p, 'w', encoding='utf-8') as fo: fo.write(text)
    return True


def gen_module(prog, mods, npdm, outdir, title, chunk_instrs, say):
    funcs = prog.funcs
    order = sorted(funcs)
    # split by instruction count
    chunks = []; cur = []; n = 0
    for a in order:
        f = funcs[a]; cur.append(f); n += len(f.addrs)
        if n >= chunk_instrs: chunks.append(cur); cur = []; n = 0
    if cur: chunks.append(cur)
    files = []
    t0 = time.time()
    for ci, ch in enumerate(chunks):
        text = '\n'.join(codegen.emit_function(prog, f, funcs) for f in ch)
        # only prototype what this chunk references
        refs = set(re.findall(r'\bF_[0-9A-F]+\b', text))
        protos = ''.join('void %s(CPU* RESTRICT c, u64 e);\n' % r for r in sorted(refs))
        p = os.path.join(outdir, 'code_%03d.c' % ci)
        write_if_changed(p, '#include "cpu.h"\n' + protos + text + '\n')
        files.append(p)
        if ci % 20 == 0 or ci == len(chunks) - 1:
            say('  C generated: %d/%d chunks (%.0fs)' % (ci + 1, len(chunks), time.time() - t0))
    # main module: tables + interpreter
    ents = []
    for a in order:
        f = funcs[a]
        for l in sorted(f.leaders): ents.append((l, f.name))
    names = sorted({f.name for f in funcs.values()})
    idx = {n: i for i, n in enumerate(names)}
    L = ['#include "cpu.h"', '#include "cpu_helpers.c"']
    L += ['void %s(CPU* RESTRICT c, u64 e);' % n for n in names]
    L.append(codegen.gen_interp(step_mode=False))
    L.append('GuestFn swr_interp_entry;')
    L.append('static const GuestFn FNS[%d]={%s};' % (max(1, len(names)), ','.join(names) or '0'))
    L.append('static const u32 ENT_OFF[%d]={%s};' % (max(1, len(ents)), ','.join('%d' % (a - nxloader.CODE_BASE) for a, _ in ents) or '0'))
    L.append('static const u32 ENT_FN[%d]={%s};' % (max(1, len(ents)), ','.join(str(idx[n]) for _, n in ents) or '0'))
    L.append('static u64 ENT_ADDR[%d]; static GuestFn ENT_PTR[%d];' % (max(1, len(ents)), max(1, len(ents))))
    L.append('typedef struct SwrModInfo { const char* name; u64 base, size; u8 build_id[32]; u32 text_off, text_size, ro_off, ro_size, data_off, data_size, bss_size; u32 is_nro; } SwrModInfo;')
    mi = []
    for m in mods:
        bid = (m.build_id + b'\0' * 32)[:32]
        mi.append('{"%s",0x%XULL,0x%XULL,{%s},%d,%d,%d,%d,%d,%d,%d,%d}' % (
            m.name, m.base, m.size, ','.join(str(b) for b in bid), m.text[0], m.text[1], m.ro[0], m.ro[1], m.data[0], m.data[1],
            m.bss, 2 if getattr(m, 'deferred', False) else 1 if getattr(m, 'nro', False) else 0))
    L.append('static const SwrModInfo MODS[%d]={%s};' % (len(mods), ','.join(mi)))
    lo = min(m.base + m.text[0] for m in mods); hi = max(m.base + m.text[0] + m.text[1] for m in mods)
    np_ = nxloader.parse_npdm(npdm)
    L.append('''typedef struct SwrModule { u32 abi; u32 nmods; const SwrModInfo* mods; u32 nentries; const u64* entry_addr; const GuestFn* entry_fn;
  GuestFn interp; u64 code_lo, code_hi; const char* title; u64 title_id; u32 main_stack, main_prio, main_core;
  void (*init)(const RtAPI* rt); u64 (*step)(CPU* c, u32 w, u64 pc); } SwrModule;''')
    L.append('static const RtAPI* g_rt;')
    L.append('static void mod_init(const RtAPI* rt){ g_rt=rt; }')
    L.append('static SwrModule MOD;')
    L.append('SWR_EXPORT const SwrModule* swr_module(void){')
    L.append(' for(u32 i=0;i<%d;i++){ ENT_ADDR[i]=0x%XULL+ENT_OFF[i]; ENT_PTR[i]=FNS[ENT_FN[i]]; }' % (len(ents), nxloader.CODE_BASE))
    L.append(' swr_interp_entry=swr_interp;')
    L.append(' MOD.abi=%d; MOD.nmods=%d; MOD.mods=MODS; MOD.nentries=%d; MOD.entry_addr=ENT_ADDR; MOD.entry_fn=ENT_PTR; MOD.interp=swr_interp;' % (ABI, len(mods), len(ents)))
    L.append(' MOD.code_lo=0x%XULL; MOD.code_hi=0x%XULL; MOD.title="%s"; MOD.title_id=0x%XULL;' % (lo, hi, title.replace('"', ''), np_['title_id']))
    L.append(' MOD.main_stack=%d; MOD.main_prio=%d; MOD.main_core=%d; MOD.init=mod_init; return &MOD; }' % (np_['stack'], np_['prio'], np_['core']))
    p = os.path.join(outdir, 'module.c')
    write_if_changed(p, '\n'.join(L) + '\n')
    files.insert(0, p)
    say('C code: %d files, %.1f MB, %d entries' % (len(files), sum(os.path.getsize(x) for x in files) / 1e6, len(ents)))
    return files


# Compiler-reported dependencies and file contents, not the names or clocks of the old objects.
_CPU_INCLUDE = b'#include "cpu.h"'
_HELPER_INCLUDE = b'#include "cpu_helpers.c"'
_DYNAMIC_C = re.compile(rb'\b__(?:DATE|TIME|TIMESTAMP|BASE_FILE)__\b')
_CC_SETTINGS = ('PATH', 'PATHEXT', 'CPATH', 'C_INCLUDE_PATH', 'CPLUS_INCLUDE_PATH', 'INCLUDE',
                'COMPILER_PATH', 'LIBRARY_PATH', 'GCC_EXEC_PREFIX', 'GCC_SPECS', 'SDKROOT',
                'DEVELOPER_DIR', 'MACOSX_DEPLOYMENT_TARGET', 'IPHONEOS_DEPLOYMENT_TARGET',
                'SOURCE_DATE_EPOCH', 'LD_LIBRARY_PATH', 'DYLD_LIBRARY_PATH', 'SYSTEMROOT', 'CONDA_PREFIX')


def _content_hash(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''): h.update(chunk)
    return h.hexdigest()


def _cache_key(*parts):
    return hashlib.sha256(json.dumps(parts, ensure_ascii=True, separators=(',', ':')).encode('ascii')).hexdigest()


def _dependency_paths(output, src):
    """Read one make rule, with compiler-escaped spaces, dollars and drive paths."""
    prefix = b'swr_object:'
    data = output.replace(b'\\\r\n', b' ').replace(b'\\\n', b' ').strip()
    if not data.startswith(prefix) or b'\n' in data or b'\r' in data: return None
    data = data[len(prefix):]
    fields, field = [], bytearray()
    i = 0
    while i < len(data):
        c = data[i]; i += 1
        if c in b' \t':
            if field: fields.append(os.path.abspath(os.fsdecode(bytes(field)))); field.clear()
        elif c == 36:  # GNU make escapes a dollar by doubling it
            if i == len(data) or data[i] != 36: return None
            field.append(c); i += 1
        elif c == 92 and i < len(data) and data[i] in b' \t#\\:':
            field.append(data[i]); i += 1
        elif c in b'#\x00': return None
        else: field.append(c)
    if field: fields.append(os.path.abspath(os.fsdecode(bytes(field))))
    src = os.path.normcase(os.path.abspath(src))
    if not fields or os.path.normcase(fields[0]) != src: return None
    return tuple(dict.fromkeys(p for p in fields[1:] if os.path.normcase(p) != src))


def _preamble_group(src, data):
    first, _, body = data.partition(b'\n')
    group = first.rstrip(b'\r')
    if group == _CPU_INCLUDE:
        line, _, tail = body.partition(b'\n')
        if line.rstrip(b'\r') == _HELPER_INCLUDE:
            group += b'\n' + _HELPER_INCLUDE
            body = tail
        # No other directives, including alternate tokens or continuations. Unknown TUs get
        # their own probe; a future generated include must not be mistaken for a plain chunk.
        if not any(t in body for t in (b'#', b'%:', b'??=', b'\\\n', b'\\\r\n')):
            return (os.path.dirname(src), group)
    return (src, None)


class ObjectKeys:
    def __init__(self, cc, flags, target_win, extra_flags):
        self.cc, self.flags, self.env = cc, flags, cc_env(cc)
        self.inputs, self.groups, self.deps, self.specs = {}, {}, {}, {}
        self.base = None
        # These can select hidden inputs (response files, plugins, specs) or host CPU flags.
        # The compiler still gets the original options; do not guess a key for them.
        try:
            cc_path = self.compiler_path(cc)
            if not cc_path: return
            self.cc = cc_path
            opaque_env = ('LD_PRELOAD', 'DYLD_INSERT_LIBRARIES', 'GCC_SPECS', 'CCC_OVERRIDE_OPTIONS')
            if extra_flags or any(self.env.get(v) for v in opaque_env):
                return
            with open(cc_path, 'rb') as f: magic = f.read(4)
            if magic[:2] != b'MZ' and magic not in (b'\x7fELF', b'\xcf\xfa\xed\xfe', b'\xca\xfe\xba\xbe', b'\xca\xfe\xba\xbf'):
                return  # no assumption that a wrapper's executable is its whole toolchain
            version = self.query(['-v'] if is_tcc(cc) else ['--version'])
            if version is None: return
            kind = version.lower()
            tools = [cc_path]
            if is_tcc(cc):
                if b'tcc version' not in kind: return
                target = version
            else:
                target = self.query(['-dumpmachine'])
                if not target: return
                if b'clang version' not in kind:
                    # GCC's executable is only a driver; the frontend and assembler create the object.
                    for name in ('cc1', 'as'):
                        answer = self.query(['-print-prog-name=' + name])
                        tool = answer and self.compiler_path(os.fsdecode(answer.strip()))
                        if not tool: return
                        tools.append(tool)
                    self.gcc_specs('specs', optional=True)
            identities = [(path, self.file_hash(path)) for path in tools]
            self.base = _cache_key('swr-object-v2', ABI, target_win, MAC, sys.platform, platform.machine(),
                                   os.getcwd(), cc, flags, version.hex(), target.hex(), identities,
                                   [(name, path, self.inputs.get(path)) for name, path in self.specs.items()],
                                   [(name, self.env.get(name)) for name in _CC_SETTINGS])
        except (OSError, UnicodeError, ValueError, subprocess.TimeoutExpired):
            pass  # the ordinary compile remains available without reuse

    def compiler_path(self, name):
        path = shutil.which(name, path=self.env.get('PATH')) or (name if os.path.isfile(name) else None)
        return os.path.abspath(path) if path else None

    def query(self, args):
        p = subprocess.run([self.cc] + args, stdin=subprocess.DEVNULL, capture_output=True,
                           env=self.env, timeout=15)
        return (p.stdout or p.stderr).strip() if p.returncode == 0 else None

    def gcc_specs_path(self, name):
        reply = self.query(['-print-file-name=' + name])
        if not reply: raise ValueError('unrecognized GCC specs search')
        path = os.fsdecode(reply)
        if path == name and not os.path.isfile(path): return None
        if not os.path.isfile(path): raise ValueError('unreadable GCC specs')
        return os.path.abspath(path)

    def gcc_specs(self, name, *, optional=False):
        # The bundled Windows GCC can load a specs file and an optional nested specs file.
        # They change code-generation options without changing the driver executable or flags.
        if name in self.specs: return
        if len(self.specs) >= 16: raise ValueError('opaque GCC specs tree')
        path = self.gcc_specs_path(name)
        self.specs[name] = path
        if not path:
            if optional: return
            raise ValueError('missing included GCC specs')
        with open(path, 'rb') as f: payload = f.read((1 << 20) + 1)
        if len(payload) > 1 << 20: raise ValueError('opaque GCC specs file')
        self.inputs[path] = hashlib.sha256(payload).hexdigest()
        for line in payload.splitlines():
            line = line.strip()
            if not line.startswith(b'%include'): continue
            m = re.fullmatch(rb'%include(_noerr)?[ \t]+<([^>]+)>', line)
            if not m: raise ValueError('opaque GCC specs include')
            self.gcc_specs(os.fsdecode(m[2]), optional=bool(m[1]))

    def file_hash(self, path, c_source=False):
        if path not in self.inputs:
            if c_source:
                with open(path, 'rb') as f: data = f.read()
                if _DYNAMIC_C.search(data): raise ValueError('context-dependent C preprocessor input')
                self.inputs[path] = hashlib.sha256(data).hexdigest()
            else: self.inputs[path] = _content_hash(path)
        return self.inputs[path]

    def signature(self, src):
        if self.base is None: return None
        try:
            with open(src, 'rb') as f: data = f.read()
            if _DYNAMIC_C.search(data): return None
            group = _preamble_group(src, data)
            if group not in self.groups:
                self.groups[group] = None
                output = self.query(self.flags + ['-M', '-MT', 'swr_object', src])
                deps = output and _dependency_paths(output, src)
                if deps is None or not deps: return None
                self.groups[group] = [(p, self.file_hash(p, c_source=True)) for p in deps]
            deps = self.groups[group]
            if deps is None: return None
            self.inputs[src] = hashlib.sha256(data).hexdigest()
            self.deps[src] = tuple(p for p, _ in deps)
            return _cache_key(self.base, src, self.inputs[src], deps)
        except (OSError, UnicodeError, ValueError, subprocess.TimeoutExpired):
            return None

    def unchanged(self):
        try:
            return (all(_content_hash(p) == value for p, value in self.inputs.items()) and
                    all(self.gcc_specs_path(name) == path for name, path in self.specs.items()))
        except (OSError, UnicodeError, ValueError, subprocess.TimeoutExpired):
            return False


def _verified_object(obj, sig):
    try:
        with open(obj + '.sha256', 'rb') as f: marker = f.read(131)
        if len(marker) != 130 or not marker.startswith(sig.encode('ascii') + b' '): return False
        return os.path.getsize(obj) > 0 and marker[65:] == (_content_hash(obj) + '\n').encode('ascii')
    except OSError:
        return False


def compile_all(files, cc, opt, outdir, target_win, jobs, say, extra_flags=()):
    if is_tcc(cc):
        flags = ['-w', '-I', RT] + tcc_b(cc)
    else:
        flags = ['-O' + opt, '-fno-strict-aliasing', '-fwrapv', '-w', '-I', RT, '-foptimize-sibling-calls', '-fno-semantic-interposition']
        if MAC: flags += ['-ffp-contract=off']   # no FMUL+FADD -> FMADD fusing on arm64 hosts: the guest rounds twice
        if not target_win: flags += ['-fPIC', '-fvisibility=hidden']
        flags += list(extra_flags)
    t0 = time.time()
    done = [0]; lock = threading.Lock()
    keys = ObjectKeys(cc, flags, target_win, extra_flags)
    plan = []
    for src in files:
        source_path = os.path.abspath(src)
        sig = keys.signature(source_path)
        suffix = '.v2-' + sig[:32] + '.o' if sig else '.uncached.o'
        plan.append((source_path, os.path.splitext(source_path)[0] + suffix, sig))

    # Independent invocations cannot share a partially written temporary object. Keep changes
    # staged until all compiles succeed and the inputs for published keys are still the same.
    with tempfile.TemporaryDirectory(prefix='.swr-objects-', dir=outdir) as stage:
        def one(item):
            index, (src, obj, sig) = item
            tmp, err = None, None
            if not (sig and _verified_object(obj, sig)):
                tmp = os.path.join(stage, '%d.o' % index)
                dep_flags = ['-MD', '-MF', tmp + '.d', '-MT', 'swr_object'] if sig else []
                err = run_cc([keys.cc] + flags + dep_flags + ['-c', src, '-o', tmp], cc, env=keys.env)
                if err is None and (not os.path.isfile(tmp) or not os.path.getsize(tmp)):
                    err = 'The compiler did not produce an object.'
                if err is None and sig:
                    try:
                        with open(tmp + '.d', 'rb') as f: actual = _dependency_paths(f.read(), src)
                    except (OSError, UnicodeError): actual = None
                    if actual != keys.deps[src]: err = 'Compiler dependency list changed. Retry the build.'
            with lock:
                done[0] += 1; n = done[0]
            if n % 10 == 0 or n == len(files):
                say('  compiled %d/%d (%.0fs)' % (n, len(files), time.time() - t0))
            return obj, sig, tmp, err

        results = []
        with ThreadPoolExecutor(max_workers=jobs) as ex:
            for obj, sig, tmp, err in ex.map(one, enumerate(plan)):
                if err:
                    ex.shutdown(cancel_futures=True)
                    raise SystemExit('Compilation failed:\n' + err[-4000:])
                results.append((obj, sig, tmp))
        if any(sig and tmp for _, sig, tmp in results) and not keys.unchanged():
            raise SystemExit('Build inputs changed during compilation. Retry the build.')
        pending = [(obj, sig, tmp) for obj, sig, tmp in results if tmp]
        for obj, sig, tmp in pending:
            if sig:
                with open(tmp + '.sha256', 'wb') as f:
                    f.write(('%s %s\n' % (sig, _content_hash(tmp))).encode('ascii'))
        if pending:
            # A key can have multiple producers; serialize each output/receipt pair. A crash
            # between the two replacements leaves a miss, never a trusted partial object.
            with _build_lock_file(os.path.join(outdir, '.swr-objects.lock'), wait=True):
                for obj, sig, tmp in pending:
                    replace_retry(tmp, obj)
                    if sig: replace_retry(tmp + '.sha256', obj + '.sha256')
        reused = sum(tmp is None for _, _, tmp in results)
        say('  object cache: %d reused, %d compiled' % (reused, len(results) - reused))
    return [obj for obj, _, _ in results]


def link_module(objs, cc, out, target_win, say):
    # big games have hundreds of objects and windows caps command lines at ~32K, so use an @rsp file
    # (gcc and tcc both take it) with short relative names
    bdir = os.path.dirname(os.path.abspath(objs[0])) if objs else '.'
    names = [os.path.relpath(os.path.abspath(o), bdir).replace('\\', '/') for o in objs]
    rsp = os.path.join(bdir, 'objects.rsp')
    with open(rsp, 'w') as fo:
        fo.write('\n'.join('"%s"' % n for n in names) + '\n')
    out = os.path.abspath(out)
    if os.path.isfile(cc): cc = os.path.abspath(cc)
    if is_tcc(cc):
        cmd = [cc, '-shared', '-o', out] + tcc_b(cc) + ['@objects.rsp']
    else:
        cmd = [cc, '-shared', '-o', out, '@objects.rsp']
        if not target_win: cmd += ['-lm']
        else: cmd += ['-static-libgcc']
        # the module calls into the runtime executable (-rdynamic on Linux); ld64 wants those left for dyld
        if MAC and not target_win: cmd += ['-undefined', 'dynamic_lookup']
    err = run_cc(cmd, cc, cwd=bdir)
    if err: raise SystemExit('Linking failed:\n' + err[-4000:])
    if is_tcc(cc):
        # tcc also writes an export list next to the dll that nothing uses
        d = os.path.splitext(out)[0] + '.def'
        if os.path.isfile(d): os.remove(d)
        if not target_win: elf_stack_not_exec(out)


def elf_stack_not_exec(path):
    """tcc 0.9.27 writes no PT_GNU_STACK, so the loader thinks the library needs an executable stack
    and glibc 2.41+ refuses to dlopen it. we append a copy of the program headers plus a
    read/write PT_GNU_STACK at the end of the file and point the ELF header there, glibc copies
    program headers that no segment maps"""
    with open(path, 'r+b') as f:
        h = f.read(64)
        if h[:4] != b'\x7fELF' or h[4] != 2: return
        phoff, = struct.unpack_from('<Q', h, 32)
        phentsize, phnum = struct.unpack_from('<HH', h, 54)
        f.seek(phoff)
        ph = f.read(phentsize * phnum)
        types = [struct.unpack_from('<I', ph, i * phentsize)[0] for i in range(phnum)]
        # already there, or a PT_PHDR that would point at the old copy
        if 0x6474e551 in types or 6 in types: return
        end = f.seek(0, 2)
        pad = -end % 8
        f.write(bytes(1) * pad + ph + struct.pack('<IIQQQQQQ', 0x6474e551, 6, 0, 0, 0, 0, 0, 16))
        f.seek(32)
        f.write(struct.pack('<Q', end + pad))
        f.seek(56)
        f.write(struct.pack('<H', phnum + 1))


def runtime_path(target_win, backend):
    return os.path.join(HERE, 'bin', 'runtime_%s_%s%s' % ('win64' if target_win else 'macos' if MAC else 'linux', backend,
                                                           '.exe' if target_win else ''))


def _runtime_workers(jobs):
    # ImGui and the renderer are large C++/C translation units. Do not multiply their peak
    # memory by all logical processors on a workstation (or all host CPUs visible to a runner).
    available = getattr(os, 'process_cpu_count', os.cpu_count)() or 1
    if jobs is not None and jobs < 1:
        raise ValueError('jobs must be at least 1')
    return min(8, available, jobs if jobs is not None else available)


def _build_runtime_units(cc, srcs, out, cflags, ldflags, c_standard, workers, say):
    """Each source has a private object; link once in source order, never completion order."""
    out = os.path.abspath(out)
    workers = min(workers, len(srcs))
    say('  runtime: compiling %d sources, up to %d at a time' % (len(srcs), workers))
    with tempfile.TemporaryDirectory(prefix='.swr-rt-', dir=os.path.dirname(out)) as tmp:
        # Different directories may contain same-named sources. An index also avoids putting
        # source names/paths in object names; keep the final link command short on Windows.
        objs = [os.path.join(tmp, '%d.o' % i) for i in range(len(srcs))]
        def compile_one(src, obj):
            flags = c_standard if src.endswith('.c') else []
            err = run_cc([cc] + cflags + flags + ['-c', src, '-o', obj], cc)
            if err: raise SystemExit('Runtime compilation failed (%s):\n%s' % (os.path.basename(src), err[-4000:]))
        with ThreadPoolExecutor(max_workers=workers) as pool:
            pending = [pool.submit(compile_one, src, obj) for src, obj in zip(srcs, objs)]
            try:
                for f in as_completed(pending): f.result()
            except BaseException:
                for f in pending: f.cancel()
                raise
        # Keep the previous runnable binary if either compilation or the final link fails.
        staged = os.path.join(tmp, os.path.basename(out))
        err = run_cc([cc] + objs + ['-o', staged] + ldflags, cc)
        if err: raise SystemExit('Runtime linking failed:\n' + err[-4000:])
        replace_retry(staged, out)


def build_runtime(cc, out, target_win, backend, say, opt='2', jobs=None):
    if is_tcc(cc):
        # bcn, SPIRV-Cross and OpenH264 are C++
        raise SystemExit('TCC cannot build the runtime: build it once with GCC (--build-runtime --cc gcc), '
                         'or use the prebuilt one from the release (%s).' % os.path.relpath(runtime_path(target_win, backend), HERE))
    gl = backend != 'headless'
    osd = 'win' if target_win else 'mac' if MAC else 'lin'   # runtime/<lib>/<osd>/ prebuilt static libraries
    extra = ['gpu_gl', 'gl_load', 'shader', 'shader_proc', 'astc', 'glq', 'glq_gen'] if gl else ['gpu_nogl', 'shader_proc']
    srcs = [os.path.join(RT, s + '.c') for s in RUNTIME_SRC + extra] + [os.path.join(RT, 'backend_%s.c' % backend), os.path.join(RT, 'entry.c')]
    if gl: srcs += [os.path.join(RT, 'bcn', 'bcn.cpp'), os.path.join(RT, 'bcn', 'bcdec.cpp')]
    # LSFG (uses the user's Lossless.dll), desktop GL only
    spvc = None
    if gl and backend in ('win32', 'x11'):
        spvc = os.path.join(RT, 'spvc', osd, 'libspvc.a')
        if os.path.isfile(spvc): srcs += [os.path.join(RT, 'lsfg.c'), os.path.join(RT, 'lsfg_spvc.cpp')]
        else: spvc = None
    if gl and not spvc: srcs += [os.path.join(RT, 'lsfg_stub.c')]
    # renderer=vulkan: Eden's video_core (GPL-3.0) when runtime/edenvk/<os>/libedenvk.a is built (runtime/edenvk/build_lib.py)
    evk = os.path.join(RT, 'edenvk', osd)
    evk_libs = [os.path.join(evk, 'libedenvk.a'), os.path.join(evk, 'libsirit.a')]
    edenvk = gl and backend in ('win32', 'x11') and all(os.path.isfile(x) for x in evk_libs) and not os.environ.get('SWR_NO_EDENVK')
    if not edenvk: srcs += [os.path.join(RT, 'edenvk_stub.c')]
    # F6 recorder (Media Foundation). Upstream's pad_win32.c is not built: this fork reads pads through its own SDL3 path
    if target_win and backend == 'win32': srcs += [os.path.join(RT, 'rec_win32.c')]
    # OpenJamboree: in-game Esc menu (runtime/menu.cpp) with Dear ImGui (MIT, runtime/imgui)
    menu = (target_win and backend == 'win32') or (not target_win and not MAC and backend == 'x11')
    # OpenJamboree online play: the host's built-in server (runtime/online.c) on Mbed TLS + nghttp2, built once by
    # tools/build_net_libs.py into runtime/{mbedtls,nghttp2}/<os>/; without them the runtime builds without hosting
    netlibs = [os.path.join(RT, 'mbedtls', osd, 'libmbedtls.a'), os.path.join(RT, 'nghttp2', osd, 'libnghttp2.a')]
    online = gl and all(os.path.isfile(x) for x in netlibs)
    srcs += [os.path.join(RT, 'online.c'), os.path.join(RT, 'npln.c')] if online else [os.path.join(RT, 'online_stub.c')]
    if menu: srcs += [os.path.join(RT, 'menu.cpp')] + [os.path.join(RT, 'imgui', f) for f in
                      ('imgui.cpp', 'imgui_draw.cpp', 'imgui_tables.cpp', 'imgui_widgets.cpp', 'imgui_impl_opengl3.cpp')]
    # NVDEC/VIC video: link OpenH264 (BSD) statically if we have it for this target
    oh = os.path.join(RT, 'oh264', osd)
    h264_libs = [os.path.join(oh, 'libdecoder.a'), os.path.join(oh, 'libcommon.a')]
    if not all(os.path.isfile(lib) for lib in h264_libs):
        h264_libs = [os.path.join(oh, 'libopenh264.a')]
    h264 = all(os.path.isfile(lib) for lib in h264_libs) and backend in ('win32', 'x11', 'sdl', 'headless')
    srcs += [os.path.join(RT, 'host1x.c')]
    if not target_win and not MAC: srcs += [os.path.join(RT, 'glibc_compat.c')]   # runs on glibc 2.34+ (Ubuntu 22.04, Debian 12)
    # hwopus: libopus (BSD), same rule as OpenH264
    op = os.path.join(RT, 'opus', osd)
    opus = os.path.isfile(os.path.join(op, 'libopus.a')) and backend in ('win32', 'x11', 'sdl', 'headless')
    # VP9 WebM movies: indexed from RomFS and decoded with libvpx (BSD), linked when runtime/vp9/<os>/libvpx.a exists
    vp = os.path.join(RT, 'vp9', osd)
    vp9 = os.path.isfile(os.path.join(vp, 'libvpx.a')) and backend in ('win32', 'x11', 'sdl', 'headless')
    # Keep platform driver switches that may affect both compilation and linkage in both calls.
    # The C dialect belongs to C inputs only (clang rejects -std=gnu17 on C++ sources).
    driver = ['-O' + opt]
    cflags = ['-w', '-fno-strict-aliasing', '-I', RT, '-I', os.path.join(RT, 'bcn'), '-I', os.path.join(RT, 'spvc'),
              '-I', os.path.join(RT, 'oh264', 'include'), '-I', os.path.join(RT, 'opus', 'include')]
    ldflags = ['-Wl,-S']
    if target_win and backend == 'win32': cflags += ['-DSWR_RECORD_AUDIO']
    if MAC: cflags += ['-I', os.path.join(RT, 'khronos')]   # macOS doesn't ship GL/glcorearb.h
    if backend == 'sdl': cflags += ['-DSWR_BACKEND_SDL']
    if not h264: cflags += ['-DSWR_NO_H264']
    if not opus: cflags += ['-DSWR_NO_OPUS']
    if vp9: cflags += ['-DSWR_HAVE_VP9', '-I', os.path.join(RT, 'vp9', 'include')]
    if online:
        cflags += ['-I', os.path.join(RT, 'mbedtls', 'include'), '-I', os.path.join(RT, 'nghttp2', 'lib', 'includes')]
        ldflags += netlibs + (['-lbcrypt'] if target_win else [])
    if spvc: ldflags += [spvc]
    # renderer=vulkan: the NVN layer (runtime/nvn, built by tools/build_nvn.py), Windows and Linux
    nvn_lib = os.path.join(HERE, 'build', 'nvn', 'libnvn.a')
    if target_win and backend == 'win32' and os.path.isfile(nvn_lib) and not os.environ.get('SWR_NO_NVN'):
        cflags += ['-DSWR_HAVE_NVN']
        ldflags += [nvn_lib, '-lbcrypt', '-luuid']
    nvn_lin = os.path.join(HERE, 'build', 'nvn_lin', 'libnvn.a')
    if not target_win and backend == 'x11' and os.path.isfile(nvn_lin) and not os.environ.get('SWR_NO_NVN'):
        cflags += ['-DSWR_HAVE_NVN']
        ldflags += [nvn_lin, '-lstdc++', '-ldl', '-lpthread']
    if h264: ldflags += h264_libs
    if opus: ldflags += [os.path.join(op, 'libopus.a')]
    if vp9: ldflags += [os.path.join(vp, 'libvpx.a')]
    if edenvk: ldflags += evk_libs + (['-luuid', '-lole32', '-lshell32', '-lntdll'] if target_win else [])
    if spvc or h264 or edenvk or menu:
        # static on Linux too, so the runtime doesn't depend on the libstdc++ version of the distro
        ldflags += ['-lstdc++'] if target_win else ['-lc++'] if MAC else ['-Wl,-Bstatic', '-lstdc++', '-Wl,-Bdynamic', '-static-libgcc']
    if target_win:
        driver += ['-static', '-mwindows' if backend == 'win32' else '-mconsole']
        ldflags += ['-lws2_32', '-liphlpapi', '-lgdi32', '-lwinmm', '-luser32', '-lopengl32', '-lcomdlg32', '-lshell32', '-lole32', '-loleaut32']
        if backend == 'win32': ldflags += ['-lmfplat', '-lmfreadwrite', '-lmfuuid', '-lole32']
    elif MAC:
        # ld64 exports executable globals by default; main.c's weak hook needs to be named.
        ldflags += ['-lpthread', '-lm', '-Wl,-U,_swr_module_static']
        if backend == 'sdl':
            c, ld = sdl3_flags()
            cflags += c
            ldflags += ld
    else:
        driver += ['-rdynamic']
        ldflags += ['-lpthread', '-ldl', '-lm']
        if backend == 'x11': ldflags += ['-lX11', '-lGL']
    _build_runtime_units(cc, srcs, out, driver + cflags, driver + ldflags,
                         [] if target_win or MAC else ['-std=gnu17'], _runtime_workers(jobs), say)


def sync_tree(src, dst):
    """copy the files that are new or changed (size or time); copy2 keeps the time for the next check"""
    # ROMFS trees can contain many large files. On Linux, let rsync compare and
    # transfer only changed files instead of opening and copying each one here.
    rsync = shutil.which('rsync') if sys.platform.startswith('linux') else None
    if rsync:
        os.makedirs(dst, exist_ok=True)
        cmd = [rsync, '-rlt', '--modify-window=2', '--itemize-changes',
               '--out-format=%i', '--', os.path.join(os.path.abspath(src), ''),
               os.path.join(os.path.abspath(dst), '')]
        result = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                text=True, errors='replace')
        if result.returncode:
            detail = result.stderr.strip() or 'no error details'
            raise RuntimeError('rsync failed while copying ROMFS: ' + detail)
        # Itemized regular files and symlinks count as copied entries; directory
        # creation lines do not.
        return sum(line.startswith(('>f', '<f', '>L', '<L', 'cL'))
                   for line in result.stdout.splitlines())

    # Keep the portable path for Windows and Linux installs without rsync.
    copied = 0
    for root, dirs, names in os.walk(src):
        droot = os.path.join(dst, os.path.relpath(root, src))
        os.makedirs(droot, exist_ok=True)
        for n in names:
            s = os.path.join(root, n); d = os.path.join(droot, n)
            ss = os.stat(s)
            try:
                ds = os.stat(d)
                if ds.st_size == ss.st_size and abs(ds.st_mtime - ss.st_mtime) < 2: continue
            except OSError:
                pass
            shutil.copy2(s, d); copied += 1
    return copied


def copy_data(mods, npdm, romfs, entry, datadir, say):
    ex = os.path.join(datadir, 'exefs'); os.makedirs(ex, exist_ok=True)
    if os.path.isfile(entry) and entry.lower().endswith('.nro'):
        shutil.copyfile(entry, os.path.join(ex, 'main.nro'))
        if isinstance(romfs, (bytes, bytearray)):
            with open(os.path.join(datadir, 'romfs.bin'), 'wb') as fo: fo.write(romfs)
        # icon and title for the tool
        for which, name in ((0, 'icon.jpg'), (1, 'control.nacp')):
            blob = nxloader.nro_asset(mods[0], which)
            if blob: open(os.path.join(datadir, name), 'wb').write(blob)
        return
    # compare contents, not sizes: after a game update main.npdm (and sometimes an NSO) keeps its
    # size, and the runtime refuses an NSO whose build id differs from the recompiled one
    src = nxloader.find_exefs(entry)
    for n in os.listdir(src):
        s = os.path.join(src, n); d = os.path.join(ex, n)
        if os.path.isfile(s) and not (os.path.isfile(d) and filecmp.cmp(s, d, shallow=False)):
            shutil.copyfile(s, d)
    # icon and title for the tool, if the dump has the control data (control/ or next to exefs/)
    root = os.path.dirname(os.path.normpath(src))
    for d in (root, os.path.join(root, 'control')):
        for name in ('control.nacp', 'icon_AmericanEnglish.dat', 'icon.jpg', 'icon.png'):
            s = os.path.join(d, name)
            if os.path.isfile(s): shutil.copyfile(s, os.path.join(datadir, name))
    if isinstance(romfs, str):
        dst = os.path.join(datadir, 'romfs')
        if os.path.abspath(romfs) != os.path.abspath(dst):
            first = not os.path.exists(dst)
            if first: say('Copying romfs (may take a while)...')
            if sys.platform.startswith('linux') and not shutil.which('rsync'):
                say('rsync is unavailable; using the built-in ROMFS copy fallback')
            n = sync_tree(romfs, dst)
            if n and not first: say('romfs: %d changed files copied' % n)


def set_ini_key(path, key, value, title):
    lines = open(path, encoding='utf-8').read().splitlines() if os.path.exists(path) else (INI % {'title': title}).splitlines()
    out, done = [], False
    for ln in lines:
        if ln.split('=', 1)[0].strip() == key: out.append('%s=%s' % (key, value)); done = True
        else: out.append(ln)
    if not done: out += ['[Game]', '%s=%s' % (key, value)]
    with open(path, 'w', encoding='utf-8') as fo: fo.write('\n'.join(out) + '\n')


def check_writable(*paths):
    # a running game locks its exe and dll: say so before spending minutes compiling
    for p in paths:
        if os.path.exists(p):
            try:
                with open(p, 'ab'): pass
            except OSError:
                raise SystemExit('%s is in use. Close the game and try again.' % p)


def sdl3_flags():
    """SDL3 from Homebrew (brew install sdl3): pkg-config when it knows it, else Homebrew's prefix"""
    try:
        import shlex
        def get(group):
            return shlex.split(subprocess.run(['pkg-config', group, 'sdl3'], capture_output=True, text=True, check=True).stdout)
        return get('--cflags'), get('--libs')
    except (OSError, subprocess.CalledProcessError):
        p = '/opt/homebrew' if os.path.isdir('/opt/homebrew/include/SDL3') else '/usr/local'
        return ['-I', p + '/include'], ['-L', p + '/lib', '-Wl,-rpath,' + p + '/lib', '-lSDL3']


INI = """; %(title)s - SwitchRecomp settings
; This file is rewritten (organized, with every option explained) the first time the game starts.
[Display]
language=1
"""


@contextmanager
def _build_lock_file(path, *, wait=False):
    with open(path, 'a+b') as lock:
        try:
            if os.name == 'nt':
                import msvcrt
                lock.seek(0); msvcrt.locking(lock.fileno(), msvcrt.LK_LOCK if wait else msvcrt.LK_NBLCK, 1)
            else:
                import fcntl
                fcntl.flock(lock, fcntl.LOCK_EX | (0 if wait else fcntl.LOCK_NB))
        except OSError as e:
            if e.errno in (errno.EACCES, errno.EAGAIN, errno.EDEADLK):
                raise SystemExit('This output already has a build in progress. Wait or use a different --outdir.') from None
            raise
        yield


def generated_build_lock(directory):
    """One changing generated-source tree and linker output per destination, with parallel TUs inside it."""
    return _build_lock_file(os.path.join(directory, '.swr-build.lock'))


def main():
    ap = argparse.ArgumentParser(description='Recompiles a Switch game into a native executable.')
    ap.add_argument('input', nargs='?', help='game folder (exefs/ + romfs/) or .nro file')
    ap.add_argument('-o', '--out', help='output name (no extension)')
    ap.add_argument('--outdir', help='output folder')
    ap.add_argument('--cc', help='C compiler (gcc, clang, tcc, x86_64-w64-mingw32-gcc)')
    ap.add_argument('-O', default='2', help='optimization level (0-3)')
    ap.add_argument('--jobs', type=int, help='maximum simultaneous compilations (runtime also caps at 8)')
    ap.add_argument('--chunk', type=int, default=30000, help='instructions per C file')
    ap.add_argument('--target', choices=['auto', 'win64', 'linux'], default='auto')
    ap.add_argument('--backend', choices=['auto', 'win32', 'x11', 'sdl', 'headless'], default='auto')
    ap.add_argument('--native', action='store_true', help='optimize for THIS processor (-march=native)')
    ap.add_argument('--no-build', action='store_true', help='only generate the C code and copy the game data')
    ap.add_argument('--keep-c', action='store_true', help=argparse.SUPPRESS)   # the C is always kept, for rebuilds
    ap.add_argument('--interp-only', action='store_true', help='(diagnostics) no recompilation, everything interpreted')
    ap.add_argument('--runtime', help='use an already built runtime (.exe) instead of building it')
    ap.add_argument('--build-runtime', action='store_true', help='build bin/runtime_<target>_<backend> with GCC and exit')
    ap.add_argument('--link', action='store_true', help='read exefs/romfs from the dump folder at run time (game_dump= in the .ini) instead of copying them')
    ap.add_argument('-q', '--quiet', action='store_true')
    a = ap.parse_args()
    if a.jobs is not None and a.jobs < 1: ap.error('--jobs must be at least 1')
    game_jobs = a.jobs if a.jobs is not None else os.cpu_count() or 4
    say = (lambda m: None) if a.quiet else (lambda m: print(m, flush=True))
    target_win = a.target == 'win64' or (a.target == 'auto' and sys.platform.startswith('win'))
    backend = a.backend if a.backend != 'auto' else ('win32' if target_win else 'sdl' if MAC else 'x11')
    if a.build_runtime:
        cc = find_cc(a.cc, target_win)
        if not cc: raise SystemExit('C compiler not found: %s' % (a.cc or 'gcc'))
        out = runtime_path(target_win, backend)
        os.makedirs(os.path.dirname(out), exist_ok=True)
        check_writable(out)
        say('Compiling the runtime (%s) with %s...' % (backend, os.path.basename(cc)))
        build_runtime(cc, out, target_win, backend, say, a.O, a.jobs)
        say('Done: %s' % out)
        return
    if not a.input: ap.error('the game folder or .nro file is required')
    # check the compiler first, not after minutes of translation
    cc = None
    if not a.no_build:
        cc = find_cc(a.cc, target_win)
        if not cc: raise SystemExit('C compiler not found: %s' % a.cc if a.cc else 'No C compiler found (gcc, clang or tcc).')
    say('SwitchRecomp - use your own copy of the game. No games or keys included.')
    try:
        mods, npdm, romfs = nxloader.load_program(a.input)
    except (ValueError, OSError) as e:
        raise SystemExit('Cannot load the game: %s' % e)
    for m in mods:
        say('  %-8s %010X  code %.1f MB  .eh_frame functions %d' % (m.name, m.base, m.text[1] / 1048576.0, len(m.fde)))
    info = nxloader.parse_npdm(npdm)
    # a folder name is used as is ("Game v1.0" must not lose ".0"), a file loses its extension
    src_name = os.path.basename(os.path.normpath(a.input))
    if os.path.isfile(a.input): src_name = os.path.splitext(src_name)[0]
    title = a.out or (info['name'] if info['name'] not in ('Application', '') else None) or src_name
    title = ''.join(ch for ch in title if ch.isalnum() or ch in '-_ ').strip() or 'Game'
    outdir = os.path.abspath(a.outdir or os.getcwd())
    os.makedirs(outdir, exist_ok=True)
    base = os.path.join(outdir, title)
    exe = base + ('.exe' if target_win else '')
    modout = base + ('_code.dll' if target_win else '_code.dylib' if MAC else '_code.so')

    if not a.no_build: check_writable(exe, modout)
    hints = []
    hp = base + '.hints'
    if os.path.exists(hp):
        with open(hp) as fi:
            for ln in fi:
                try: hints.append(int(ln.strip(), 16))
                except ValueError: pass
        say('Previous execution hints: %d' % len(hints))
    prog = codegen.Program(mods, hints)
    if a.interp_only:
        prog.funcs = {}; prog.extra_entries = set()
    else:
        say('Analyzing the code...')
        prog.analyze(say)
    build = base + '_build'
    os.makedirs(build, exist_ok=True)
    with generated_build_lock(build):
        say('Translating ARM64 to C...')
        files = gen_module(prog, mods, npdm, build, title, a.chunk, say)
        datadir = base + '_data'
        if a.link and isinstance(romfs, str) and not (os.path.isfile(a.input) and a.input.lower().endswith('.nro')):
            # nothing of the game is copied: the runtime reads the user's dump where it is. only the title/icon for the tool
            os.makedirs(datadir, exist_ok=True)
            root = os.path.dirname(os.path.normpath(nxloader.find_exefs(a.input)))
            for d in (root, os.path.join(root, 'control')):
                for name in ('control.nacp', 'icon_AmericanEnglish.dat'):
                    if os.path.isfile(os.path.join(d, name)): shutil.copyfile(os.path.join(d, name), os.path.join(datadir, name))
            set_ini_key(base + '.ini', 'game_dump', root, title)
            say('Linked the dump in place: %s' % root)
        else:
            copy_data(mods, npdm, romfs, a.input, datadir, say)
        if not os.path.exists(base + '.ini'):
            with open(base + '.ini', 'w', encoding='utf-8') as fo: fo.write(INI % {'title': title})
        if a.no_build: return
        say('Compiling with %s (-O%s, %d at a time)...' % (os.path.basename(cc), a.O, game_jobs))
        extra = []
        if a.native and not is_tcc(cc): extra.append('-march=native')
        if os.environ.get('SWR_CFLAGS') and not is_tcc(cc): extra += os.environ['SWR_CFLAGS'].split()   # e.g. -march for someone else's cpu
        objs = compile_all(files, cc, a.O, build, target_win, game_jobs, say, extra)
        say('Linking %s ...' % os.path.basename(modout))
        link_module(objs, cc, modout, target_win, say)
        if a.runtime:
            shutil.copyfile(a.runtime, exe)
        else:
            pre = runtime_path(target_win, backend)
            if os.path.exists(pre):
                shutil.copyfile(pre, exe)
            else:
                say('Compiling the runtime (%s)...' % backend)
                build_runtime(cc, exe, target_win, backend, say, jobs=a.jobs)
        if target_win and backend == 'win32':
            sdl = os.path.join(HERE, 'lib', 'SDL3.dll')
            if os.path.isfile(sdl):
                dst = os.path.join(os.path.dirname(exe), 'SDL3.dll')
                if os.path.abspath(sdl) != os.path.abspath(dst):
                    shutil.copyfile(sdl, dst + '.tmp')
                    replace_retry(dst + '.tmp', dst)
        if not target_win: os.chmod(exe, 0o755)
        say('Done: %s' % exe)


if __name__ == '__main__':
    main()
