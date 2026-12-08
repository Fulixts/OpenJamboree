"""Names the OpenGL call in a crash report's "call at runtime+X" (bug 54).

  python tools/glq_call_name.py <runtime exe of that release> <X in hex>

X is the queued wrapper the OpenGL thread was running (runtime/glq_gen.c: e_<name> calls r_<name>). The wrapper's
pointer variable r_<name> is found in the queue table g_glq_tab ({name, &r_<name>, q_<name>, pvar}), which gives
the name. Needs capstone (pip install capstone).
"""
import struct, sys

import capstone


def load(path):
    data = open(path, 'rb').read()
    pe = struct.unpack_from('<I', data, 0x3c)[0]
    nsec, = struct.unpack_from('<H', data, pe + 6)
    optsz, = struct.unpack_from('<H', data, pe + 20)
    base, = struct.unpack_from('<Q', data, pe + 24 + 24)
    secs = []
    for i in range(nsec):
        o = pe + 24 + optsz + i * 40
        vsz, va, rsz, rptr = struct.unpack_from('<IIII', data, o + 8)
        secs.append((va, max(vsz, rsz), rptr, rsz))
    return data, base, secs


def name_of(path, off):
    data, base, secs = load(path)

    def file_off(rva):
        for va, size, rptr, rsz in secs:
            if va <= rva < va + size and rva - va < rsz:
                return rptr + rva - va
        return None

    def cstr(va):
        o = file_off(va - base)
        if o is None:
            return None
        end = data.find(b'\0', o)
        s = data[o:end]
        return s.decode() if 0 < len(s) < 80 and s.isascii() else None

    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
    md.detail = True
    o = file_off(off)
    assert o is not None, 'offset outside the exe'
    for ins in md.disasm(data[o:o + 0x100], base + off):
        for op in ins.operands:
            if op.type == capstone.x86.X86_OP_MEM and op.mem.base == capstone.x86.X86_REG_RIP:
                target = ins.address + ins.size + op.mem.disp
                to = file_off(target - base)
                # r_<name> itself, or a .refptr slot holding its address (code outside glq_gen.c, e.g. e_bb in glq.c)
                for t in (target, struct.unpack_from('<Q', data, to)[0] if to is not None else None):
                    i = data.find(struct.pack('<Q', t)) if t else -1
                    while i >= 8:
                        n = cstr(struct.unpack_from('<Q', data, i - 8)[0])
                        if n and n.startswith('gl'):
                            return n
                        i = data.find(struct.pack('<Q', t), i + 1)
        if ins.mnemonic == 'ret':
            break
    return None


if __name__ == '__main__':
    n = name_of(sys.argv[1], int(sys.argv[2], 16))
    print(n or 'not a single queued call: a synchronous one (glClientWaitSync, glFinish, a readback) or a runtime '
               'function; the lines before the crash say which')
