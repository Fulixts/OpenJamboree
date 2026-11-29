/* Self-check for the 4 KB guest pages on top of 16 KB host pages (macOS arm64, runtime/plat.c). No game data.
   Build and run from the repo root:
     clang -std=gnu17 -w -fno-strict-aliasing -Iruntime tools/ci/test_mac_pages.c runtime/plat.c -o test_mac_pages && ./test_mac_pages
   Also builds on Linux (4 KB host pages: every check still holds). Exit code 0 = all checks passed. */
#include "rt.h"
#include <signal.h>
#include <setjmp.h>
#include <sys/mman.h>
#include <unistd.h>
#ifdef __APPLE__
#include <sys/ucontext.h>
#endif

/* what plat.c needs from the rest of the runtime */
char g_exedir[1024], g_exename[256]="test_mac_pages"; int g_identity_mem;
void crash_report(void* pc, void* a, int sig){ (void)pc; (void)a; (void)sig; }
void gpu_crash_note(void){}

static sigjmp_buf jb; static volatile int last_sig; static void* volatile last_addr; static volatile u64 last_pc;
static void on_fault(int sig, siginfo_t* si, void* uc){ last_sig=sig; last_addr=si->si_addr;
#if defined(__APPLE__) && defined(__aarch64__)
  last_pc=((ucontext_t*)uc)->uc_mcontext->__ss.__pc;
#else
  (void)uc; last_pc=1;
#endif
  siglongjmp(jb,1); }
static int can_read(volatile u8* p){ if(sigsetjmp(jb,1)) return 0; (void)*p; return 1; }
static int can_write(volatile u8* p){ if(sigsetjmp(jb,1)) return 0; u8 v=*p; *p=v; return 1; }

static int fails;
#define CHECK(c) do{ if(!(c)){ printf("FAIL line %d: %s\n",__LINE__,#c); fails++; } }while(0)

int main(void){
  struct sigaction sa; memset(&sa,0,sizeof sa); sa.sa_sigaction=on_fault; sa.sa_flags=SA_SIGINFO;
  sigaction(SIGSEGV,&sa,NULL); sigaction(SIGBUS,&sa,NULL);
  long hp=sysconf(_SC_PAGESIZE); printf("host page %ld bytes\n",hp);

  /* the runtime's real reservation size */
  u8* m=plat_vm_reserve(AS_SIZE); CHECK(m!=NULL); if(!m) return 1;
  printf("reserved %llu GB at %p\n",(unsigned long long)(AS_SIZE>>30),(void*)m);
  CHECK(!can_read(m));
  CHECK(last_sig==SIGSEGV || last_sig==SIGBUS); CHECK(last_addr==(void*)m); CHECK(last_pc!=0);

  u8* g=m+0x100000;   /* host page aligned (16 KB and 4 KB) */
  /* commit one 4 KB page in the middle of a host page */
  CHECK(!plat_vm_commit(g+0x1000,0x1000)); CHECK(can_write(g+0x1000)); memset(g+0x1000,0x11,0x1000);
  CHECK(!plat_vm_commit(g+0x2000,0x1000)); memset(g+0x2000,0x22,0x1000);
  /* release the first: its bytes go back to zero, the neighbour keeps its data */
  plat_vm_decommit(g+0x1000,0x1000);
  CHECK(g[0x2000]==0x22 && g[0x2FFF]==0x22);
  if(hp>0x1000) CHECK(g[0x1000]==0 && g[0x1FFF]==0); else CHECK(!can_read(g+0x1000));
  /* commit again: reads zero */
  CHECK(!plat_vm_commit(g+0x1000,0x1000)); CHECK(g[0x1000]==0 && g[0x1800]==0);
  /* release both: the host page is dropped and faults again */
  plat_vm_decommit(g+0x1000,0x2000); CHECK(!can_read(g+0x2000));
  CHECK(!plat_vm_commit(g+0x2000,0x1000)); CHECK(g[0x2000]==0);
  plat_vm_decommit(g+0x2000,0x1000);

  /* a range across a host page edge, released in two pieces */
  u8* e=g+0x10000+hp-0x1000;
  CHECK(!plat_vm_commit(e,0x2000)); memset(e,0x33,0x2000);
  plat_vm_decommit(e,0x1000); CHECK(e[0x1000]==0x33); CHECK(can_write(e+0x1000));
  plat_vm_decommit(e+0x1000,0x1000); CHECK(!can_read(e+0x1000)); CHECK(!can_read(e));

  /* decommit of a range that was never committed doesn't touch committed neighbours */
  CHECK(!plat_vm_commit(g+0x20000,0x1000)); g[0x20000]=0x44;
  plat_vm_decommit(g+0x21000,0x1000); CHECK(g[0x20000]==0x44);
  plat_vm_decommit(g+0x20000,0x1000);

  /* read-only: a 4 KB page inside a used host page stays writable, a whole host page becomes read-only */
  CHECK(!plat_vm_commit(g+0x40000,2*hp)); g[0x40000]=0x55;
  plat_vm_readonly(g+0x40000+0x1000,0x1000); if(hp>0x1000) CHECK(can_write(g+0x40000)); else CHECK(!can_write(g+0x41000));
  plat_vm_readonly(g+0x40000+hp,hp); CHECK(can_read(g+0x40000+hp)); CHECK(!can_write(g+0x40000+hp));
  CHECK(!plat_vm_commit(g+0x40000+hp,hp)); CHECK(can_write(g+0x40000+hp));
  plat_vm_decommit(g+0x40000,2*hp);

  /* page 0 as mem_init does it: 64 KB, then null_trap makes it read-only */
  CHECK(!plat_vm_commit(m,0x10000)); CHECK(can_write(m)); plat_vm_readonly(m,0x10000); CHECK(!can_write(m+0x8000)); CHECK(can_read(m));

  /* timed condition wait */
  { PMutex mu; PCond cv; pm_init(&mu); pc_init(&cv); pm_lock(&mu); u64 t=plat_ns(); int r=pc_wait(&cv,&mu,20000000); t=plat_ns()-t; pm_unlock(&mu);
    CHECK(r==1); CHECK(t>=15000000 && t<500000000); }

  /* informational: is the guest range free for renderer=vulkan's identity mapping? */
  { void* a=mmap((void*)AS_BASE,AS_SIZE-AS_BASE,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_NORESERVE,-1,0);
    printf("identity range %llx-%llx: %s (landed at %p)\n",(unsigned long long)AS_BASE,(unsigned long long)AS_SIZE,
      a==(void*)AS_BASE? "free" : "taken", a); if(a!=MAP_FAILED) munmap(a,AS_SIZE-AS_BASE); }

  printf(fails? "%d check(s) failed\n" : "all checks passed\n",fails);
  return fails!=0; }
