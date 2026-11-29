/* arm64-host check of the recompiler's helpers (runtime/cpu.h, cpu_helpers.c) and of a64.py's C, no game data.
   Built and run by test_arm64_helpers.py, which generates TESTS_INC: for every instruction in its list a native
   function (the real instruction, run on this Mac) plus the C a64.py emits for it (static, as in the game's code) and
   the interpreter (swr_step). Random and edge-case inputs go through all three; every register, NZCV and FPSR.QC
   must match bit for bit. Then a few threads hammer the exclusives / LSE / CASP / LDAR-STLR helpers.
   On a non-arm64 host only the build is checked (there is no native instruction to compare against) */
#include "cpu.h"
#include "cpu_helpers.c"
#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>

GuestFn swr_interp_entry;
static void rt_undef(CPU* c, u64 pc, u32 w){ (void)c; fprintf(stderr, "undef %08X at %llX\n", w, (unsigned long long)pc); }
static void rt_fpcr(CPU* c){ (void)c; }
static const RtAPI g_rt = {0, rt_undef, 0, 0, 0, rt_fpcr, 0, 0};
static u8 g_mem[4096];

#include TESTS_INC   /* swr_step, the T_* functions and TESTS[] */

#if defined(__aarch64__)
/* state block the native functions load and store: v0..v3, x9..x12, nzcv, fpsr */
typedef struct { V128 v[4]; u64 x[4]; u64 nzcv, fpsr; } St;

static u64 g_seed = 0x9E3779B97F4A7C15ull;
static u64 rnd(void){ g_seed ^= g_seed << 13; g_seed ^= g_seed >> 7; g_seed ^= g_seed << 17; return g_seed; }

static const u32 F32P[] = {0, 0x80000000, 0x3F800000, 0xBF800000, 0x3F000000, 0x3FC00000, 0x40200000, 0xC0200000, 0x7F800000,
  0xFF800000, 0x7FC00000, 0x7FC12345, 0xFFC00001, 0x7F800001, 0x7FA00000, 0xFF800123, 0x00000001, 0x807FFFFF, 0x7F7FFFFF,
  0x00800000, 0x4F000000, 0x4EFFFFFF, 0xCF000000, 0xCF000001, 0x4F800000, 0x5F000000, 0x5F800000, 0x5EFFFFFF, 0xDF000000,
  0x3EFFFFFF, 0x47000000, 0xC7000080, 0x477FFF00, 0x387FC000, 0x33800000};
static const u64 F64P[] = {0, 0x8000000000000000ull, 0x3FF0000000000000ull, 0xBFF0000000000000ull, 0x3FE0000000000000ull,
  0x3FF8000000000000ull, 0x4004000000000000ull, 0xC004000000000000ull, 0x7FF0000000000000ull, 0xFFF0000000000000ull,
  0x7FF8000000000000ull, 0x7FF8000000012345ull, 0xFFF8000000000001ull, 0x7FF0000000000001ull, 0x7FF4000000000000ull,
  0xFFF0000000000123ull, 1, 0x800FFFFFFFFFFFFFull, 0x7FEFFFFFFFFFFFFFull, 0x0010000000000000ull, 0x41E0000000000000ull,
  0x41DFFFFFFFC00000ull, 0xC1E0000000000000ull, 0xC1E0000000200000ull, 0x41F0000000000000ull, 0x43E0000000000000ull,
  0x43F0000000000000ull, 0x43DFFFFFFFFFFFFFull, 0xC3E0000000000000ull, 0x3FDFFFFFFFFFFFFFull, 0x380FFFFFFFFFFFFFull,
  0x47EFFFFFE0000000ull, 0x36A0000000000000ull};
static const u16 F16P[] = {0, 0x8000, 0x3C00, 0xBC00, 0x3800, 0x3E00, 0x4100, 0xC100, 0x7C00, 0xFC00, 0x7E00, 0x7E55, 0xFE01,
  0x7C01, 0x7D00, 0xFC23, 0x0001, 0x83FF, 0x7BFF, 0x0400, 0x7800, 0xF800, 0x57FF, 0x3555};
static const u64 IP[] = {0, 1, ~0ull, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, 0x7FFFFFFFFFFFFFFFull, 0x8000000000000000ull, 0xFFFF,
  0x8000, 0x7FFF, 0x80, 0x7F, 0xFF, 0x100000000ull, 0xFFFFFFFF80000000ull, 2, 3, 0x10, 0x40};

/* kind: 's' f32 lanes, 'd' f64 lanes, 'h' f16 lanes, 'i' integers */
static u32 pick32(void){ u64 q = rnd(), sel = q % 100;
  return sel < 55 ? F32P[(q >> 8) % (sizeof F32P/4)] : sel < 75 ? (u32)(q >> 32) : (0x3E000000u + (u32)((q >> 32) % 0x02000000u)) ^ (u32)(q >> 20 & 1) << 31; }
static u64 pick64(void){ u64 q = rnd(), sel = q % 100;
  return sel < 55 ? F64P[(q >> 8) % (sizeof F64P/8)] : sel < 75 ? rnd() : (0x3FC0000000000000ull + rnd() % 0x0040000000000000ull) ^ (q >> 40 & 1) << 63; }
static u16 pick16(void){ u64 q = rnd(), sel = q % 100;
  return sel < 55 ? F16P[(q >> 8) % (sizeof F16P/2)] : sel < 75 ? (u16)(q >> 32) : (u16)((0x3000 + (q >> 32) % 0x1800) ^ (q >> 50 & 1) << 15); }
static u64 pickint(void){ u64 q = rnd(); return q % 100 < 40 ? IP[(q >> 8) % (sizeof IP/8)] : rnd() >> (q >> 8) % 64; }

/* kind: 's' f32 lanes, 'd' f64 lanes, 'h' f16 lanes, 'i' integers */
static void fill(St* s, int kind){
  for(int r = 0; r < 4; r++)
    switch(kind){
      case 's': for(int k = 0; k < 4; k++) s->v[r].s[k] = pick32(); break;
      case 'd': for(int k = 0; k < 2; k++) s->v[r].d[k] = pick64(); break;
      case 'h': for(int k = 0; k < 8; k++) s->v[r].h[k] = pick16(); break;
      default: for(int k = 0; k < 2; k++) s->v[r].d[k] = rnd() & 1 ? rnd() : pickint(); }
  for(int r = 0; r < 4; r++){ u64 p = rnd() % 3;
    s->x[r] = p == 0 ? pickint() : kind == 'd' ? pick64() : kind == 's' ? pick32() : kind == 'h' ? pick16() : rnd(); }
}

static void to_cpu(CPU* c, const St* s){
  memset(c, 0, sizeof *c); c->mem = g_mem; c->rt = &g_rt;
  for(int r = 0; r < 4; r++){ c->v[r] = s->v[r]; c->x[9+r] = s->x[r]; } }

static void from_cpu(St* s, const CPU* c){
  for(int r = 0; r < 4; r++){ s->v[r] = c->v[r]; s->x[r] = c->x[9+r]; }
  s->nzcv = get_nzcv(c); s->fpsr = c->fpsr; }

static int same(const St* a, const St* b){
  return !memcmp(a->v, b->v, sizeof a->v) && !memcmp(a->x, b->x, sizeof a->x) && a->nzcv == b->nzcv
      && ((a->fpsr ^ b->fpsr) & 0x08000000u) == 0; }   /* QC only: the helpers don't keep IOC/IXC/... */

/* plain C arithmetic doesn't pin which operand's NaN comes out when both are NaNs (the compiler may swap the operands
   of + and *), so tests marked with an upper-case kind only check that a NaN came out where the console gives one */
static void nan_canon(St* s, int kind){
  for(int r = 0; r < 4; r++){
    if(kind == 'S'){ for(int k = 0; k < 4; k++) if((s->v[r].s[k] & 0x7FFFFFFFu) > 0x7F800000u) s->v[r].s[k] = 0x7FC00000u; }
    else for(int k = 0; k < 2; k++) if((s->v[r].d[k] & ~(1ull << 63)) > 0x7FF0000000000000ull) s->v[r].d[k] = 0x7FF8000000000000ull; } }

static void dump(const char* what, const St* s){
  printf("    %-6s", what);
  for(int r = 0; r < 4; r++) printf(" v%d=%016llx_%016llx", r, (unsigned long long)s->v[r].d[1], (unsigned long long)s->v[r].d[0]);
  printf("\n          ");
  for(int r = 0; r < 4; r++) printf(" x%d=%016llx", 9+r, (unsigned long long)s->x[r]);
  printf(" nzcv=%x qc=%d\n", (unsigned)(s->nzcv >> 28), (int)(s->fpsr >> 27 & 1)); }

/* ---- concurrency: exclusives, LSE, CASP and LDAR/STLR from several threads ---- */
#define NT 4
#define NI 200000
static _Alignas(64) u8 g_shared[256];
static void* worker(void* arg){
  CPU c; memset(&c, 0, sizeof c); u8* M = g_shared; (void)arg;
  for(int i = 0; i < NI; i++){
    u64 v; do v = ldx(&c, M, 0, 3); while(stx(&c, M, 0, 3, v + 1));                         /* LDXR/STXR add */
    u64 a, b; do ldxp(&c, M, 16, 3, &a, &b); while(stxp(&c, M, 16, 3, a + 1, b + 2));        /* LDXP/STXP pair */
    swr_lse(M, 32, 2, 0, 1);                                                                   /* LDADD w */
    for(;;){ u64 e0 = RD64(48), e1 = RD64(56), o0 = e0, o1 = e1;                               /* CASP x */
      swr_casp(M, 48, 3, &o0, &o1, e0 + 1, e1 + 3); if(o0 == e0 && o1 == e1) break; }
  }
  return 0; }

static volatile int g_mp_bad;
static void* mp_writer(void* arg){ u8* M = g_shared; (void)arg;
  for(u64 i = 1; i <= NI; i++){ WR64(128, i); WR64(136, i); STLR_(u64, 192, i); } return 0; }
static void* mp_reader(void* arg){ u8* M = g_shared; (void)arg; u64 last = 0;
  while(last < NI){ u64 f = LDAR_(u64, 192); if(f == last) continue;
    u64 d0 = RD64(128), d1 = RD64(136); if(d0 < f || d1 < f) g_mp_bad++; last = f; }
  return 0; }

static int threads_test(void){
  pthread_t t[NT]; memset(g_shared, 0, sizeof g_shared);
  for(int i = 0; i < NT; i++) pthread_create(&t[i], 0, worker, 0);
  for(int i = 0; i < NT; i++) pthread_join(t[i], 0);
  u8* M = g_shared; u64 n = (u64)NT * NI; int bad = 0;
  if(RD64(0) != n){ printf("  ldx/stx counter %llu, want %llu\n", (unsigned long long)RD64(0), (unsigned long long)n); bad++; }
  if(RD64(16) != n || RD64(24) != 2*n){ printf("  ldxp/stxp pair %llu/%llu\n", (unsigned long long)RD64(16), (unsigned long long)RD64(24)); bad++; }
  if(RD32(32) != (u32)n){ printf("  lse add %u\n", RD32(32)); bad++; }
  if(RD64(48) != n || RD64(56) != 3*n){ printf("  casp pair %llu/%llu\n", (unsigned long long)RD64(48), (unsigned long long)RD64(56)); bad++; }
  pthread_t w, r; pthread_create(&r, 0, mp_reader, 0); pthread_create(&w, 0, mp_writer, 0);
  pthread_join(w, 0); pthread_join(r, 0);
  if(g_mp_bad){ printf("  ldar/stlr message passing: %d stale reads\n", g_mp_bad); bad++; }
  printf("threads: %s\n", bad ? "FAIL" : "ok"); return bad; }

int main(int argc, char** argv){
  int iters = argc > 1 ? atoi(argv[1]) : 20000, fails = 0, nst = 0;
  __asm__ __volatile__("msr fpcr, xzr");   /* guest default: RN, no FZ, no DN */
  for(int t = 0; TESTS[t].name; t++){
    const TestCase* T = &TESTS[t]; int bad[2] = {0, 0}; if(T->st) nst++;
    for(int i = 0; i < iters; i++){
      St in, nat, emu; CPU c; memset(&in, 0, sizeof in); fill(&in, T->kind | 0x20);
      nat = in; T->native(&nat); nat.fpsr &= 0x08000000u;
      for(int pass = 0; pass < 2; pass++){   /* 0 interpreter, 1 the static C */
        if(bad[pass] || (pass == 1 && !T->st)) continue;
        to_cpu(&c, &in);
        if(pass == 0) swr_step(&c, T->w, 0x1000); else T->st(&c, 0x1000);
        from_cpu(&emu, &c);
        if(!same(&nat, &emu) && T->kind < 'a'){ St n2 = nat; nan_canon(&n2, T->kind); nan_canon(&emu, T->kind); if(same(&n2, &emu)) continue; }
        if(!same(&nat, &emu)){
          printf("FAIL %-36s %08X %s (input %d)\n", T->name, T->w, pass ? "static" : "interp", i);
          dump("in", &in); dump("native", &nat); dump("emu", &emu); bad[pass] = 1; }
      }
    }
    fails += bad[0] || bad[1];
  }
  int n = 0; while(TESTS[n].name) n++;
  printf("instructions: %d tested (%d with static code), %d failed, %d inputs each\n", n, nst, fails, iters);
  fails += threads_test();
  return fails ? 1 : 0; }
#else
int main(void){ int n = 0; while(TESTS[n].name) n++; printf("built for a non-arm64 host: %d instructions, nothing run\n", n); return 0; }
#endif
