# CI check of the recompiler's C on an arm64 host (no game data): every instruction below runs natively, through the
# C that a64.py emits for it and through the generated interpreter (swr_step), on random and edge-case inputs, and the
# results must match bit for bit (test_arm64_helpers.c). Also compiles the whole interpreter and the harness for
# x86-64 (-c only) so the shared C stays buildable there. Needs clang; on a non-arm64 host only the builds run.
#   python tools/ci/test_arm64_helpers.py [iterations]
import os, platform, re, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, '..', '..'))
RT = os.path.join(ROOT, 'runtime')
sys.path.insert(0, ROOT)
import a64, codegen

CC = os.environ.get('CC', 'clang')
FLAGS = ['-O2', '-std=gnu17', '-fno-strict-aliasing', '-fwrapv', '-w', '-I', RT]

# (assembly, input kind: s f32, d f64, h f16, i integer; S/D: f32/f64 where only NaN-ness is compared when both operands
# are NaNs, see nan_canon in the .c). Registers: v0..v3 and x9..x12 are inputs and outputs
TESTS = []
for t in 'sd':
    TESTS.append(('fnmul %s3, %s0, %s1' % (t, t, t), t.upper()))
    for op in ('fadd', 'fsub', 'fmul', 'fdiv', 'fmax', 'fmin', 'fmaxnm', 'fminnm', 'fmulx', 'fabd', 'frecps', 'frsqrts'):
        TESTS.append(('%s %s3, %s0, %s1' % (op, t, t, t), t))
    for op in ('fmadd', 'fmsub', 'fnmadd', 'fnmsub'):
        TESTS.append(('%s %s3, %s0, %s1, %s2' % (op, t, t, t, t), t))
    for op in ('fabs', 'fneg', 'fsqrt', 'frintn', 'frinta', 'frintm', 'frintp', 'frintz', 'frintx', 'frinti', 'frecpe',
               'frsqrte', 'frecpx'):
        TESTS.append(('%s %s3, %s0' % (op, t, t), t))
    for op in ('fcvtzs', 'fcvtzu', 'fcvtns', 'fcvtnu', 'fcvtas', 'fcvtau', 'fcvtms', 'fcvtmu', 'fcvtps', 'fcvtpu'):
        for r in 'wx':
            TESTS.append(('%s %s9, %s0' % (op, r, t), t))
    for r in 'wx':
        TESTS += [('fcvtzs %s9, %s0, #16' % (r, t), t), ('fcvtzu %s9, %s0, #5' % (r, t), t),
                  ('scvtf %s3, %s9' % (t, r), 'i'), ('ucvtf %s3, %s9' % (t, r), 'i'), ('scvtf %s3, %s9, #8' % (t, r), 'i'),
                  ('ucvtf %s3, %s9, #31' % (t, r), 'i')]
    TESTS += [('fcmp %s0, %s1' % (t, t), t), ('fcmpe %s0, %s1' % (t, t), t), ('fcmp %s0, #0.0' % t, t),
              ('fccmp %s0, %s1, #4, ne' % (t, t), t), ('fcsel %s3, %s0, %s1, eq' % (t, t, t), t),
              ('fcvtzs %s3, %s0' % (t, t), t), ('fcvtzu %s3, %s0' % (t, t), t), ('scvtf %s3, %s0' % (t, t), 'i'),
              ('fmov %s3, #-1.25' % t, t)]
TESTS += [('fcvt d3, s0', 's'), ('fcvt s3, d0', 'd'), ('fcvt h3, s0', 's'), ('fcvt s3, h0', 'h'), ('fcvt h3, d0', 'd'),
          ('fcvt d3, h0', 'h'), ('fmov x9, d0', 'd'), ('fmov s3, w9', 's'), ('fmov v3.d[1], x9', 'd')]
# vector FP
for a, t in (('4s', 's'), ('2d', 'd'), ('2s', 's')):
    for op in ('fadd', 'fsub', 'fmul', 'fdiv', 'fmax', 'fmin', 'fmaxnm', 'fminnm', 'fmla', 'fmls', 'fabd', 'fmulx',
               'frecps', 'frsqrts', 'fcmeq', 'fcmge', 'fcmgt', 'facge', 'facgt', 'faddp', 'fmaxp', 'fminnmp'):
        TESTS.append(('%s v3.%s, v0.%s, v1.%s' % (op, a, a, a), t))
    for op in ('fabs', 'fneg', 'fsqrt', 'frintn', 'frinta', 'frintm', 'frintx', 'frecpe', 'frsqrte', 'fcvtzs', 'fcvtzu',
               'fcvtns', 'fcvtau', 'fcvtms', 'fcvtps'):
        TESTS.append(('%s v3.%s, v0.%s' % (op, a, a), t))
    TESTS += [('scvtf v3.%s, v0.%s' % (a, a), 'i'), ('ucvtf v3.%s, v0.%s' % (a, a), 'i'),
              ('fcvtzs v3.%s, v0.%s, #8' % (a, a), t), ('ucvtf v3.%s, v0.%s, #3' % (a, a), 'i'),
              ('fcmlt v3.%s, v0.%s, #0.0' % (a, a), t)]
    e = 's' if t == 's' else 'd'
    TESTS += [('fmla v3.%s, v0.%s, v1.%s[1]' % (a, a, e), t), ('fmul v3.%s, v0.%s, v1.%s[0]' % (a, a, e), t.upper())]
TESTS += [('fmaxv s3, v0.4s', 's'), ('fminnmv s3, v0.4s', 's'), ('faddp s3, v0.2s', 's'), ('faddp d3, v0.2d', 'D'),
          ('fmla s3, s0, v1.s[2]', 's'), ('fcvtn v3.4h, v0.4s', 's'), ('fcvtn2 v3.8h, v0.4s', 's'), ('fcvtn v3.2s, v0.2d', 'd'),
          ('fcvtl v3.4s, v0.4h', 'h'), ('fcvtl2 v3.2d, v0.4s', 's'), ('fcvtxn v3.2s, v0.2d', 'd'), ('frecpe s3, s0', 's')]
# The static low-lane pairwise add and word interleaves must also match actual ARM;
# use input/output register aliases and verify upper lanes on the 64-bit forms.
TESTS += [('faddp v3.2s, v0.2s, v1.2s', 's'), ('faddp v0.2s, v0.2s, v1.2s', 's'),
          ('zip1 v0.2s, v0.2s, v1.2s', 'i'), ('zip2 v1.2s, v0.2s, v1.2s', 'i'),
          ('zip1 v3.4s, v0.4s, v1.4s', 'i'), ('zip2 v3.4s, v0.4s, v1.4s', 'i')]
# half precision arithmetic (FEAT_FP16, swr_simd)
for op in ('fadd', 'fmul', 'fmla', 'fmaxnm', 'fdiv', 'fcmge'):
    TESTS.append(('%s v3.8h, v0.8h, v1.8h' % op, 'h'))
TESTS += [('fcvtzs v3.8h, v0.8h', 'h'), ('scvtf v3.4h, v0.4h', 'i'), ('frecpe v3.8h, v0.8h', 'h'), ('fsqrt v3.8h, v0.8h', 'h')]
# integer
for r in 'wx':
    TESTS += [('clz %s11, %s9' % (r, r), 'i'), ('cls %s11, %s9' % (r, r), 'i'), ('rbit %s11, %s9' % (r, r), 'i'),
              ('rev %s11, %s9' % (r, r), 'i'), ('rev16 %s11, %s9' % (r, r), 'i'), ('sdiv %s11, %s9, %s10' % (r, r, r), 'i'),
              ('udiv %s11, %s9, %s10' % (r, r, r), 'i'), ('adds %s11, %s9, %s10' % (r, r, r), 'i'),
              ('subs %s11, %s9, %s10' % (r, r, r), 'i'), ('adcs %s11, %s9, %s10' % (r, r, r), 'i'),
              ('sbcs %s11, %s9, %s10' % (r, r, r), 'i'), ('ccmp %s9, %s10, #5, ne' % (r, r), 'i'),
              ('lsl %s11, %s9, %s10' % (r, r, r), 'i'), ('asr %s11, %s9, %s10' % (r, r, r), 'i'),
              ('ror %s11, %s9, %s10' % (r, r, r), 'i'), ('extr %s11, %s9, %s10, #7' % (r, r, r), 'i'),
              ('sbfx %s11, %s9, #3, #9' % (r, r), 'i'), ('bfi %s11, %s9, #5, #11' % (r, r), 'i')]
TESTS += [('rev32 x11, x9', 'i'), ('smulh x11, x9, x10', 'i'), ('umulh x11, x9, x10', 'i'), ('smull x11, w9, w10', 'i'),
          ('madd x11, x9, x10, x12', 'i'), ('msub w11, w9, w10, w12', 'i'), ('adds x11, x9, w10, sxtb #2', 'i')]
for b, w in (('b', 'w10'), ('h', 'w10'), ('w', 'w10'), ('x', 'x10')):
    TESTS += [('crc32%s w11, w9, %s' % (b, w), 'i'), ('crc32c%s w11, w9, %s' % (b, w), 'i')]
# vector integer, saturating, shifts, permutes, crypto
for op, a in (('sqadd', '4s'), ('uqsub', '16b'), ('sqsub', '8h'), ('uqadd', '2d'), ('sqdmulh', '8h'), ('sqrdmulh', '4s'),
              ('sqshl', '4s'), ('uqshl', '16b'), ('urshl', '8h'), ('srshl', '2d'), ('sqrshl', '4s'), ('sshl', '16b'),
              ('ushl', '2d'), ('mul', '4s'), ('mla', '8h'), ('cmtst', '16b'), ('cmhi', '4s'), ('cmgt', '2d'),
              ('smax', '8h'), ('uminp', '16b'), ('addp', '2d'), ('uabd', '16b'), ('saba', '4s'), ('srhadd', '8h'),
              ('uhsub', '16b'), ('pmul', '16b'), ('zip1', '16b'), ('uzp2', '8h'), ('trn1', '4s'), ('bsl', '16b'),
              ('bif', '16b'), ('orn', '16b')):
    TESTS.append(('%s v3.%s, v0.%s, v1.%s' % (op, a, a, a), 'i'))
for op, a in (('abs', '4s'), ('neg', '2d'), ('sqabs', '16b'), ('sqneg', '8h'), ('cnt', '16b'), ('rev64', '8h'),
              ('rev32', '16b'), ('cls', '4s'), ('clz', '8h'), ('urecpe', '4s'), ('ursqrte', '4s'), ('rbit', '16b'),
              ('cmeq', '4s'), ('not', '16b'), ('suqadd', '4s'), ('usqadd', '16b')):
    TESTS.append(('%s v3.%s, v0.%s' % (op, a, a) + (', #0' if op == 'cmeq' else ''), 'i'))
TESTS += [(x, 'i') for x in (
    'sqxtn v3.8b, v0.8h', 'uqxtn2 v3.8h, v0.4s', 'sqxtun v3.2s, v0.2d', 'xtn v3.4h, v0.4s', 'srshr v3.4s, v0.4s, #3',
    'ursra v3.8h, v0.8h, #15', 'sqshrn v3.8b, v0.8h, #2', 'uqrshrn v3.4h, v0.4s, #9', 'sqrshrun v3.2s, v0.2d, #30',
    'sqshlu v3.4s, v0.4s, #7', 'uqshl v3.16b, v0.16b, #5', 'sli v3.2d, v0.2d, #13', 'sri v3.4s, v0.4s, #31',
    'shl v3.8h, v0.8h, #4', 'ushr d3, d0, #64', 'sshr v3.2d, v0.2d, #63', 'sshll2 v3.4s, v0.8h, #3', 'ushll v3.2d, v0.2s, #0',
    'shrn v3.8b, v0.8h, #1', 'rshrn2 v3.16b, v0.8h, #8',
    'umull v3.2d, v0.2s, v1.2s', 'smlal2 v3.4s, v0.8h, v1.8h', 'sqdmull v3.4s, v0.4h, v1.4h', 'sqdmlal2 v3.2d, v0.4s, v1.4s',
    'uaddl v3.8h, v0.8b, v1.8b', 'ssubw2 v3.4s, v0.4s, v1.8h', 'addhn v3.8b, v0.8h, v1.8h', 'raddhn2 v3.16b, v0.8h, v1.8h',
    'uabdl v3.8h, v0.8b, v1.8b', 'pmull v3.1q, v0.1d, v1.1d', 'pmull2 v3.1q, v0.2d, v1.2d', 'pmull v3.8h, v0.8b, v1.8b',
    'mul v3.4s, v0.4s, v1.s[3]', 'sqdmulh v3.8h, v0.8h, v1.h[5]', 'umlal v3.2d, v0.2s, v1.s[1]',
    'addv s3, v0.4s', 'uaddlv h3, v0.16b', 'saddlv d3, v0.4s', 'umaxv b3, v0.16b', 'sminv h3, v0.8h', 'saddlp v3.4s, v0.8h',
    'uadalp v3.2d, v0.4s', 'addp d3, v0.2d', 'sqadd b3, b0, b1', 'uqsub d3, d0, d1', 'sqdmulh s3, s0, s1',
    'sqrdmulh h3, h0, v1.h[2]', 'sqxtn s3, d0', 'sqabs d3, d0', 'cmge d3, d0, d1', 'cmle d3, d0, #0',
    'tbl v3.16b, {v0.16b, v1.16b}, v2.16b', 'tbx v3.8b, {v0.16b}, v2.8b', 'tbl v3.16b, {v0.16b, v1.16b, v2.16b}, v2.16b',
    'ext v3.16b, v0.16b, v1.16b, #5', 'dup v3.8h, v0.h[6]', 'dup v3.4s, w9', 'ins v3.s[2], v0.s[1]', 'ins v3.b[9], w9',
    'umov w9, v0.h[3]', 'smov x9, v0.b[15]', 'smov w9, v0.h[1]', 'mov x9, v0.d[1]', 'movi v3.2d, #0xff00ff00ff00ff00',
    'mvni v3.4s, #0x5a, msl #8', 'orr v3.8h, #0x12, lsl #8', 'bic v3.4s, #0x81, lsl #24', 'fmov v3.4s, #-3.0',
    'aese v0.16b, v1.16b', 'aesd v0.16b, v1.16b', 'aesmc v3.16b, v0.16b', 'aesimc v3.16b, v0.16b',
    'sha1c q0, s1, v2.4s', 'sha1p q0, s1, v2.4s', 'sha1m q0, s1, v2.4s', 'sha1h s3, s0', 'sha1su0 v0.4s, v1.4s, v2.4s',
    'sha1su1 v0.4s, v1.4s', 'sha256h q0, q1, v2.4s', 'sha256h2 q0, q1, v2.4s', 'sha256su0 v0.4s, v1.4s',
    'sha256su1 v0.4s, v1.4s, v2.4s', 'eor3 v3.16b, v0.16b, v1.16b, v2.16b', 'bcax v3.16b, v0.16b, v1.16b, v2.16b',
    'rax1 v3.2d, v0.2d, v1.2d', 'xar v3.2d, v0.2d, v1.2d, #19', 'sha512h q0, q1, v2.2d', 'sha512h2 q0, q1, v2.2d',
    'sha512su0 v0.2d, v1.2d', 'sha512su1 v0.2d, v1.2d, v2.2d')]

PRO = 'ldp q0, q1, [x0]\n ldp q2, q3, [x0, #32]\n ldp x9, x10, [x0, #64]\n ldp x11, x12, [x0, #80]\n msr nzcv, xzr\n msr fpsr, xzr\n'
EPI = ('stp q0, q1, [x0]\n stp q2, q3, [x0, #32]\n stp x9, x10, [x0, #64]\n stp x11, x12, [x0, #80]\n'
       ' mrs x13, nzcv\n mrs x14, fpsr\n stp x13, x14, [x0, #96]\n ret\n')
MARCH = '-march=armv8.4-a+fp16+crypto+sha3+crc'


def run(cmd, **kw):
    r = subprocess.run(cmd, capture_output=True, text=True, **kw)
    if r.returncode:
        sys.stdout.write(r.stdout + r.stderr); raise SystemExit('failed: ' + ' '.join(cmd[:3]) + ' ...')
    return r.stdout


def words(tmp):
    """assemble every test with the toolchain and read the encodings back"""
    s = os.path.join(tmp, 'w.s'); o = os.path.join(tmp, 'w.o')
    with open(s, 'w') as f: f.write('.text\n' + ''.join(' %s\n' % a for a, _ in TESTS))
    run([CC, '-target', 'arm64-apple-macos11' if sys.platform == 'darwin' else 'aarch64-linux-gnu', MARCH, '-c', s, '-o', o])
    if shutil.which('otool'):
        out = run(['otool', '-t', o]).splitlines()[2:]
        w = [int(x, 16) for ln in out for x in ln.split()[1:]]
    else:
        b = os.path.join(tmp, 'w.bin'); run(['objcopy', '-O', 'binary', '-j', '.text', o, b])
        data = open(b, 'rb').read(); w = [int.from_bytes(data[i:i + 4], 'little') for i in range(0, len(data), 4)]
    assert len(w) == len(TESTS), (len(w), len(TESTS))
    return w


def gen(tmp, ws):
    sym = '_' if sys.platform == 'darwin' else ''
    L = [codegen.gen_interp(step_mode=True),
         'typedef struct { const char* name; u32 w; int kind; void (*native)(void*); void (*st)(CPU* RESTRICT c, u64 e); } TestCase;']
    rows = []
    for n, ((asm, kind), w) in enumerate(zip(TESTS, ws)):
        L.append('#if defined(__aarch64__)\n__asm__(".text\\n.p2align 2\\n%sT_%d:\\n %s %s\\n %s");\nvoid T_%d(void*);\n#endif' % (
            sym, n, PRO.replace('\n', '\\n'), asm, EPI.replace('\n', '\\n'), n))
        r = a64.emit_static(w, 0x1000)
        st = '0'
        if isinstance(r, str):
            L.append('static void S_%d(CPU* RESTRICT c, u64 e){ u8* const M=c->mem; (void)e; (void)M;\n %s\n}' % (n, codegen.fix_undef(r, 0x1000, w)))
            st = 'S_%d' % n
        rows.append('{"%s",0x%08Xu,%d,NAT(T_%d),%s}' % (asm, w, ord(kind), n, st))
    L.append('#if defined(__aarch64__)\n#define NAT(f) f\n#else\n#define NAT(f) 0\n#endif')
    L.append('static const TestCase TESTS[]={\n%s,\n{0}};' % ',\n'.join(rows))
    p = os.path.join(tmp, 'tests.inc')
    with open(p, 'w') as f: f.write('\n'.join(L) + '\n')
    return p


def main():
    iters = sys.argv[1] if len(sys.argv) > 1 else '20000'
    tmp = tempfile.mkdtemp(prefix='swr_arm64_')
    try:
        inc = gen(tmp, words(tmp))
        src = os.path.join(HERE, 'test_arm64_helpers.c')
        # the shared C has to keep building for x86-64 (interpreter + helpers + every static template above)
        run([CC, '-target', 'x86_64-apple-macos11' if sys.platform == 'darwin' else 'x86_64-linux-gnu'] + FLAGS +
            ['-DTESTS_INC="%s"' % inc, '-c', src, '-o', os.path.join(tmp, 'x86.o')])
        print('x86-64 build: ok')
        exe = os.path.join(tmp, 'test')
        run([CC] + FLAGS + ['-DTESTS_INC="%s"' % inc, src, '-o', exe, '-lpthread'])
        if platform.machine().lower() not in ('arm64', 'aarch64'):
            print('not an arm64 host: built only'); return 0
        r = subprocess.run([exe, iters], capture_output=True, text=True)
        sys.stdout.write(r.stdout + r.stderr)
        return r.returncode
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == '__main__':
    sys.exit(main())
