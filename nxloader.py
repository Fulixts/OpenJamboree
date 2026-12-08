# SwitchRecomp - Copyright 2026 MZ Labs
# Licensed under the GNU Affero General Public License v3.0, see LICENSE.txt and NOTICE.txt.
# Forks and derived works have to keep the credit to SwitchRecomp by MZ Labs and the startup screen.
"""
nxloader: NSO0/NRO0, MOD0, dynamic section, symbols, relocs, .eh_frame.
Load addresses are decided here and baked into the generated code, the C runtime
loads modules in the same order.
"""
import os, struct, hashlib

try:
    import lz4.block as _lz4
except Exception:           # no lz4 module, use the slow pure python one
    _lz4 = None

CODE_BASE = 0x08000000      # same as hw (39-bit AS)
PAGE = 0x1000


def lz4_block(src, size):
    if _lz4:
        return _lz4.decompress(src, uncompressed_size=size)
    out = bytearray(); i = 0; n = len(src)
    while i < n:
        tok = src[i]; i += 1
        l = tok >> 4
        if l == 15:
            while True:
                b = src[i]; i += 1; l += b
                if b != 255: break
        out += src[i:i + l]; i += l
        if i >= n: break
        off = src[i] | (src[i + 1] << 8); i += 2
        m = tok & 15
        if m == 15:
            while True:
                b = src[i]; i += 1; m += b
                if b != 255: break
        m += 4; p = len(out) - off
        if off == 0 or p < 0:
            raise ValueError('LZ4 data is damaged (bad match offset %d at byte %d): the NSO is corrupt, encrypted '
                             'or not a plain Switch executable; dump the game again' % (off, i))
        for k in range(m): out.append(out[p + k])
    return bytes(out)


def align(x, a=PAGE):
    return (x + a - 1) & ~(a - 1)


# built-in code patches, by module build id: (module, build id hex, module offset, original word, replacement, what).
# Ocarina of Time (Switch 2, 0400486024DEC000): take the "dynamic resolution disabled" path so the 3D renders at full
# scale instead of following its GPU time controller down to 480p (from Lichii's built-in patch list). The word at the
# offset has to be the original or nothing is changed. SWR_NO_BUILTIN_PATCHES=1 turns them off
BUILTIN_PATCHES = [
    ('main', 'E0F3CCFAF50065AE4EA01EB5AEB13B1A45DA3348', 0x805BD0, 0x360041E8, 0x1400020F,
     'Ocarina of Time: full resolution (tbz w8, #0 -> b)'),
    # Super Mario Party Jamboree 2.3.0: the online mode talks to the host's own server (docs/ONLINE_SPEC.md). gRPC's
    # ssl_check_peer refuses the name of the Gamesync channel's target (the auth and matchmaking channels pass), so
    # Pia drops that connection right after the TLS handshake and the players never meet. the branch to the "Peer
    # name ... is not in peer certificate" error becomes a nop: the check goes on and builds the auth context as for
    # a match. online play only ever reaches the host (lan.c resolves Nintendo's names to it)
    ('main', 'D70CE1726C979E45ED4200E9C2B23B2A258FDC18', 0xACA000, 0x340002C0, 0xD503201F,
     'Super Mario Party Jamboree: gRPC peer name check passes for the online host (cbz w0 -> nop)'),
    # the Gamesync calls carry call credentials, and gRPC's client auth filter refuses to send them when the channel's
    # auth context has no (or too low a) security level property: the calls fail as UNAVAILABLE without leaving the
    # game. the "no property" branch becomes a jump straight to the path that runs the credentials plugin
    ('main', 'D70CE1726C979E45ED4200E9C2B23B2A258FDC18', 0xACBF64, 0xB4000680, 0x1400000C,
     'Super Mario Party Jamboree: gRPC call credentials skip the security level check (cbz x0 -> b)'),
]


def apply_builtin_patches(name, image, build_id):
    if os.environ.get('SWR_NO_BUILTIN_PATCHES'): return image
    bid = build_id.hex().upper()
    for mod, want, off, orig, repl, what in BUILTIN_PATCHES:
        if mod != name or not bid.startswith(want) or off + 4 > len(image): continue
        if struct.unpack_from('<I', image, off)[0] != orig:
            print('patch skipped (different code at %#x): %s' % (off, what)); continue
        image = bytearray(image); struct.pack_into('<I', image, off, repl); image = bytes(image)
        print('patch applied: %s' % what)
    return image


# live settings in the code, by module build id: (module, build id hex, module offset, original word, C, what).
# The instruction at the offset is translated to the C (it reads c->rt->tune[]) instead of its constant, so the
# runtime can change the value while the game runs. The word has to be the original or the site is left alone.
# Super Mario Party Jamboree 1.1.0: the 16:9 aspect ratio (1.7778, 0x3FE38E39) is built with movz/movk at these
# places; the movk takes the whole value from tune[0] (the sites are from Fl4sh's 21:9 emulator mod, which writes
# 2.3889 there).
_AR32 = 'c->x[%d]=(u64)c->rt->tune[0];'


def _smpj_sites(bid, at):
    """the offsets below are 1.1.0's; at() moves a 1.1.0 module offset to this build's (main loads at 0x8006000)"""
    setter = 0x8006000 + at(0x846DD4)
    return [('main', bid, at(off), orig, _AR32 % rd, 'aspect ratio') for off, orig, rd in (
    (0x3F3134, 0x72A7FC68, 8), (0x3F34DC, 0x72A7FC68, 8), (0x498A88, 0x72A7FC68, 8), (0x49AAA8, 0x72A7FC68, 8),
    (0x4A0C2C, 0x72A7FC68, 8), (0x4A0DF0, 0x72A7FC68, 8), (0x845F30, 0x72A7FC68, 8), (0x848B30, 0x72A7FC68, 8),
    (0x845A38, 0x72A7FC69, 9), (0x845C08, 0x72A7FC69, 9), (0x86BA74, 0x72A7FC69, 9), (0x3F1428, 0xF2A7FC69, 9))] + [
    ('main', bid, at(0x860518), 0xF2E7FC68, 'c->x[8]=(u64)c->rt->tune[0]<<32;', 'aspect ratio (high half)'),
    # The HUD and menus are drawn with one 2D camera (orthographic, +-BaseWidth/2 x +-BaseHeight/2 = +-960 x +-540),
    # made once at boot by 0x885B070 through the setter 0x884D37C. Its address goes to tune[2..3] (the instruction
    # before that call; x0 is the camera there) and the runtime widens it to the aspect ratio while the game runs, so
    # the HUD keeps its shape, centred, instead of being stretched (see swr_aspect_frame).
    ('main', bid, at(0x85512C), 0x1E214001,
     '+((volatile u32*)c->rt->tune)[2]=(u32)c->x[0]; ((volatile u32*)c->rt->tune)[3]=(u32)(c->x[0]>>32);', 'HUD camera'),
    # The game reads the ratio only when a camera is set up: the perspective setter (0x884CDD4: camera, fovy, aspect,
    # near, far) bakes it into the camera's matrix and keeps fovy/aspect/near/far at +476/+472/+464/+468 (+480 = 0
    # for a perspective camera). Every camera move goes through 0x884CA80 (view x projection), so at its entry a
    # camera whose aspect came from tune[0] (the runtime tags those values: lowest two bits 10) but is no longer the
    # current one is rebuilt through the setter with the new ratio. A change in the Esc menu then shows on the next frame
    # instead of when the scene next sets up its camera, so the picture is never shown at the wrong shape.
    ('main', bid, at(0x846A80), 0xD10103FF,
     '{ u32 a_=RD32(c->x[0]+472), t_=c->rt->tune[0];'
     ' if((a_&3)==2 && a_!=t_ && a_>=0x3F99999Au && a_<=0x40866666u && RD32(c->x[0]+480)==0){'
     ' void F_%X(CPU* RESTRICT, u64); SETSB(0,RD32(c->x[0]+476)); SETSB(1,t_);'
     ' SETSB(2,RD32(c->x[0]+464)); SETSB(3,RD32(c->x[0]+468)); F_%X(c,0x%X); return; } }'
     ' c->x[31]=(u64)(c->x[31]-64);' % (setter, setter, setter), 'aspect ratio (cameras follow a change)'),
]


# 1.1.0 (upstream's build) and 2.3.0 (this fork's, checked word by word): the same code, moved by 0x7F0 below
# 0x400000 and by 0x880 above. 2.3.0 has one more movk of the ratio (0x849404) the mod doesn't list; left alone
TUNE_SITES = (_smpj_sites('5A7A58268E5F214883526141DBE4BF2ED2CCC691', lambda o: o) +
              _smpj_sites('D70CE1726C979E45ED4200E9C2B23B2A258FDC18', lambda o: o + (0x7F0 if o < 0x400000 else 0x880)))


def tune_sites(m):
    """{module offset: C} for the module, checked against its words"""
    bid = m.build_id.hex().upper(); out = {}
    if os.environ.get('SWR_NO_TUNE_SITES'): return out
    for mod, want, off, orig, c, what in TUNE_SITES:
        if mod != m.name or not bid.startswith(want) or off + 4 > len(m.image): continue
        w = struct.unpack_from('<I', m.image, off)[0]
        if w != orig: print('live setting skipped (different code at %#x, %08x): %s' % (off, w, what)); continue
        out[off] = c
    return out


class Module:
    """decompressed module image (text|ro|data|bss)"""
    def __init__(self, name, image, text, ro, data, bss, build_id=b''):
        image = apply_builtin_patches(name, image, build_id)
        self.name = name; self.image = image
        self.text = text; self.ro = ro; self.data = data      # (offset, size)
        self.bss = bss                                        # size
        self.build_id = build_id
        self.size = align(max(data[0] + data[1], len(image)) + bss)
        self.base = 0
        self.syms = {}; self.funcs = set(); self.fde = []; self.imports = []
        self.relptrs = set(); self.mod0 = None
        self.parse()

    # ---------------------------------------------------------------- parsing
    def u32(self, o): return struct.unpack_from('<I', self.image, o)[0]
    def u64(self, o): return struct.unpack_from('<Q', self.image, o)[0]
    def s32(self, o): return struct.unpack_from('<i', self.image, o)[0]

    def word(self, off):
        if 0 <= off <= len(self.image) - 4:
            return struct.unpack_from('<I', self.image, off)[0]
        return None

    def in_text(self, off):
        return self.text[0] <= off < self.text[0] + self.text[1] and not off & 3

    def parse(self):
        img = self.image
        m0 = self.u32(4)
        if m0 + 0x1C <= len(img) and img[m0:m0 + 4] == b'MOD0':
            dyn = m0 + self.s32(m0 + 4)
            self.mod0 = dict(off=m0, dynamic=dyn, bss_start=m0 + self.s32(m0 + 8), bss_end=m0 + self.s32(m0 + 12),
                             ehf_start=m0 + self.s32(m0 + 16), ehf_end=m0 + self.s32(m0 + 20))
            self.parse_dynamic(dyn)
            self.parse_eh(self.mod0['ehf_start'], self.mod0['ehf_end'])

    def parse_dynamic(self, off):
        d = {}
        while off + 16 <= len(self.image):
            tag, val = struct.unpack_from('<qQ', self.image, off); off += 16
            if tag == 0: break
            d.setdefault(tag, val)
        self.dyn = d
        strtab = d.get(5); symtab = d.get(6); syment = d.get(11, 24)
        hashoff = d.get(4)
        nsyms = 0
        if hashoff is not None:
            nsyms = self.u32(hashoff + 4)
        elif strtab and symtab and strtab > symtab:
            nsyms = (strtab - symtab) // syment
        self.symlist = []
        if symtab is not None and strtab is not None:
            for i in range(nsyms):
                o = symtab + i * syment
                if o + 24 > len(self.image): break
                nm, info, oth, shn, val, size = struct.unpack_from('<IBBHQQ', self.image, o)
                e = self.image.find(b'\0', strtab + nm)
                name = self.image[strtab + nm:e].decode('latin1') if nm else ''
                self.symlist.append((name, info, shn, val, size))
                if shn and name and (info & 15) in (1, 2, 0) and val:
                    self.syms[val] = name
                    if (info & 15) == 2 and self.in_text(val):
                        self.funcs.add(val)
                elif shn == 0 and name:
                    self.imports.append(name)
        # relocs pointing into code (vtables, callbacks)
        for rt, rs in ((7, 8), (0x17, 2)):             # DT_RELA/RELASZ, DT_JMPREL/PLTRELSZ
            base = d.get(rt); size = d.get(rs, 0)
            if base is None: continue
            for o in range(base, base + size, 24):
                if o + 24 > len(self.image): break
                r_off, r_info, r_add = struct.unpack_from('<QQq', self.image, o)
                typ = r_info & 0xFFFFFFFF
                if typ == 1027 and self.in_text(r_add):        # R_AARCH64_RELATIVE
                    self.relptrs.add(r_add)
        # absolute pointers already in .data (rare for NSO, shows up in NRO)

    # ---------------------------------------------------------------- eh_frame
    def read_enc(self, o, enc, base_for_pcrel=None, datarel=0):
        if enc == 0xFF: return None, o
        fmt = enc & 0x0F; app = enc & 0x70
        if fmt == 0x00:
            v = self.u64(o); o2 = o + 8
        elif fmt == 0x01:
            v, o2 = self.uleb(o)
        elif fmt == 0x02:
            v = struct.unpack_from('<H', self.image, o)[0]; o2 = o + 2
        elif fmt == 0x03:
            v = self.u32(o); o2 = o + 4
        elif fmt == 0x04:
            v = self.u64(o); o2 = o + 8
        elif fmt == 0x09:
            v, o2 = self.sleb(o)
        elif fmt == 0x0A:
            v = struct.unpack_from('<h', self.image, o)[0]; o2 = o + 2
        elif fmt == 0x0B:
            v = self.s32(o); o2 = o + 4
        elif fmt == 0x0C:
            v = struct.unpack_from('<q', self.image, o)[0]; o2 = o + 8
        else:
            raise ValueError('enc %x' % enc)
        if app == 0x10: v += o
        elif app == 0x30: v += datarel
        return v & 0xFFFFFFFFFFFFFFFF, o2

    def uleb(self, o):
        r = 0; s = 0
        while True:
            b = self.image[o]; o += 1; r |= (b & 0x7F) << s; s += 7
            if not b & 0x80: return r, o

    def sleb(self, o):
        r = 0; s = 0
        while True:
            b = self.image[o]; o += 1; r |= (b & 0x7F) << s; s += 7
            if not b & 0x80:
                if b & 0x40: r -= 1 << s
                return r, o

    def parse_eh(self, hs, he):
        if not (0 < hs < he <= len(self.image)): return
        try:
            ver, pe, ce, te = self.image[hs:hs + 4]
            if ver != 1: return
            o = hs + 4
            ehf, o = self.read_enc(o, pe, datarel=hs)
            cnt, o = self.read_enc(o, ce, datarel=hs)
            cies = {}
            for i in range(cnt or 0):
                loc, o = self.read_enc(o, te, datarel=hs)
                fde, o = self.read_enc(o, te, datarel=hs)
                r = self.parse_fde(fde, cies)
                if r: self.fde.append(r)
        except (struct.error, IndexError, ValueError):
            pass
        for s, n in self.fde:
            if self.in_text(s): self.funcs.add(s)

    def parse_fde(self, o, cies):
        ln = self.u32(o)
        if ln in (0, 0xFFFFFFFF): return None
        cie_ptr = o + 4 - self.u32(o + 4)
        if cie_ptr not in cies:
            cies[cie_ptr] = self.parse_cie(cie_ptr)
        enc = cies[cie_ptr]
        p = o + 8
        start, p = self.read_enc(p, enc)
        rng, p = self.read_enc(p, enc & 0x0F)
        return (start & 0xFFFFFFFF, rng)

    def parse_cie(self, o):
        p = o + 8; ver = self.image[p]; p += 1
        e = self.image.find(b'\0', p); aug = self.image[p:e].decode('latin1'); p = e + 1
        _, p = self.uleb(p); _, p = self.sleb(p)
        if ver == 1: p += 1
        else: _, p = self.uleb(p)
        enc = 0
        if aug.startswith('z'):
            _, p = self.uleb(p)
            for ch in aug[1:]:
                if ch == 'R': enc = self.image[p]; p += 1
                elif ch == 'P':
                    pe = self.image[p]; p += 1; _, p = self.read_enc(p, pe)
                elif ch == 'L': p += 1
        return enc


def load_nso(path, name=None):
    d = open(path, 'rb').read()
    if d[:4] != b'NSO0':
        raise ValueError('%s is not NSO0' % path)
    flags = struct.unpack_from('<I', d, 0xC)[0]
    segs = [struct.unpack_from('<III', d, 0x10 + i * 0x10) for i in range(3)]
    fsz = struct.unpack_from('<III', d, 0x60)
    bss = struct.unpack_from('<I', d, 0x3C)[0]
    size = segs[2][1] + segs[2][2]
    img = bytearray(size)
    for i, (foff, moff, sz) in enumerate(segs):
        raw = d[foff:foff + fsz[i]]
        if flags & (1 << i):
            raw = lz4_block(raw, sz)
        # a short slice assignment would shrink the image and shift every later segment
        if len(raw) < sz or moff + sz > size:
            raise ValueError('%s: segment %d is truncated (damaged file?)' % (path, i))
        img[moff:moff + sz] = raw[:sz]
        if flags & (8 << i):
            h = hashlib.sha256(raw[:sz]).digest()
            if h != d[0xA0 + i * 0x20:0xC0 + i * 0x20]:
                raise ValueError('%s: hash of segment %d does not match (damaged file?)' % (path, i))
    return Module(name or os.path.basename(path), bytes(img), (segs[0][1], segs[0][2]), (segs[1][1], segs[1][2]),
                  (segs[2][1], segs[2][2]), bss, d[0x40:0x60].rstrip(b'\0'))


def load_nro(path):
    d = open(path, 'rb').read()
    if d[0x10:0x14] != b'NRO0':
        raise ValueError('%s is not NRO0' % path)
    size = struct.unpack_from('<I', d, 0x18)[0]
    segs = [struct.unpack_from('<II', d, 0x20 + i * 8) for i in range(3)]
    bss = struct.unpack_from('<I', d, 0x38)[0]
    img = d[:size]
    m = Module('main', img, segs[0], segs[1], segs[2], bss, d[0x40:0x60].rstrip(b'\0'))
    m.nro = True
    m.asset = d[size:]          # icon / nacp / embedded romfs
    return m


def nro_asset(m, which):
    """icon (0), nacp (1) or romfs (2) from the NRO ASET section"""
    a = getattr(m, 'asset', b'')
    if len(a) < 0x38 or a[:4] != b'ASET': return None
    off, sz = struct.unpack_from('<QQ', a, 0x08 + which * 0x10)
    return a[off:off + sz] if sz else None


def nro_romfs(m):
    return nro_asset(m, 2)


MODULE_ORDER = ['rtld', 'main'] + ['subsdk%d' % i for i in range(10)] + ['sdk']


def find_exefs(folder):
    """game dir (with exefs/ + romfs/) or the exefs dir itself"""
    for c in (os.path.join(folder, 'exefs'), os.path.join(folder, 'ExeFS'), folder):
        if os.path.isfile(os.path.join(c, 'main')):
            return c
    return None


def romfs_nros(romfs):
    """.nro modules a game maps itself at run time through ldr:ro (super mario party). they get
    compiled with the rest at fixed bases and the runtime puts each one there when the game loads
    it (matched by build id)"""
    out = []
    if not isinstance(romfs, str) or not os.path.isdir(romfs): return out
    for dp, dn, fn in os.walk(romfs):
        dn.sort()
        for f in sorted(fn):
            if not f.lower().endswith('.nro'): continue
            p = os.path.join(dp, f)
            try:
                if os.path.getsize(p) > 256 << 20: continue
                with open(p, 'rb') as fh: hd = fh.read(0x14)
                if hd[0x10:0x14] != b'NRO0': continue
                m = load_nro(p)
            except Exception:
                continue
            m.name = 'romfs/' + os.path.relpath(p, romfs).replace('\\', '/').replace('"', '')
            m.deferred = True
            out.append(m)
    return out


def load_program(entry):
    """-> (modules sorted with bases assigned, npdm bytes, romfs path or bytes)"""
    mods = []; npdm = None; romfs = None
    if os.path.isfile(entry) and entry.lower().endswith('.nro'):
        m = load_nro(entry); mods = [m]; romfs = nro_romfs(m)
    else:
        ex = find_exefs(entry)
        if not ex:
            raise SystemExit('Cannot find exefs/main in %s' % entry)
        for n in MODULE_ORDER:
            p = os.path.join(ex, n)
            if os.path.isfile(p):
                mods.append(load_nso(p, n))
        if os.path.isfile(os.path.join(ex, 'main.npdm')):
            npdm = open(os.path.join(ex, 'main.npdm'), 'rb').read()
        root = os.path.dirname(ex) if os.path.basename(ex).lower() == 'exefs' else ex
        for c in ('romfs', 'RomFS'):
            if os.path.isdir(os.path.join(root, c)): romfs = os.path.join(root, c)
        mods += romfs_nros(romfs)
    base = CODE_BASE
    for m in mods:
        m.base = base
        base += m.size + PAGE      # guard page
    return mods, npdm, romfs


def parse_npdm(d):
    """bits of main.npdm we care about: stack size, priority, core, is64"""
    r = dict(stack=0x100000, prio=44, core=0, is64=True, aspace=3, title_id=0x0100000000001000, name='Application')
    if not d or d[:4] != b'META': return r
    r['is64'] = bool(d[0xC] & 1); r['aspace'] = (d[0xC] >> 1) & 7
    r['prio'] = d[0xE]; r['core'] = d[0xF]
    r['stack'] = struct.unpack_from('<I', d, 0x1C)[0] or 0x100000
    r['name'] = d[0x20:0x30].split(b'\0')[0].decode('latin1')
    aoff = struct.unpack_from('<I', d, 0x70)[0]
    if d[aoff:aoff + 4] == b'ACI0':
        r['title_id'] = struct.unpack_from('<Q', d, aoff + 0x10)[0]
    return r


if __name__ == '__main__':
    import sys
    mods, npdm, romfs = load_program(sys.argv[1])
    for m in mods:
        print('%-8s base=%010X size=%08X text=%X ro=%X data=%X bss=%X syms=%d funcs=%d fde=%d relptr=%d imports=%d' % (
            m.name, m.base, m.size, m.text[1], m.ro[1], m.data[1], m.bss, len(m.syms), len(m.funcs), len(m.fde),
            len(m.relptrs), len(m.imports)))
    print(parse_npdm(npdm)); print('romfs', romfs if isinstance(romfs, (str, type(None))) else len(romfs))
