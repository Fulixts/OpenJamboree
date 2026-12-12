/* No game data. Compare the actual generated static operation against the interpreter's
   shared AdvSIMD implementation. Preserve input aliases, upper lanes, FPSR/NZCV and the
   host floating-point exceptions under each supported rounding mode. */
#include "cpu.h"
#include <stdio.h>
#include <fenv.h>
#include "static_lane_cases.inc"

static unsigned random_state=0x8763421u;static u32 rnd(void){random_state^=random_state<<13;random_state^=random_state>>17;random_state^=random_state<<5;return random_state;}
static const u32 edge[]={0,0x80000000u,1,0x80000001u,0x007fffffu,0x00800000u,0x807fffffu,0x3f800000u,0xbf800000u,0x3f800001u,0x33800000u,0x7f7fffffu,0xff7fffffu,0x7f800000u,0xff800000u,0x7f800001u,0x7fc000a5u,0xff800feeu,0xffc00042u};
/* Pin the original macOS case independently of the PRNG sequence. A native
   instruction is a third oracle: two agreeing C paths are not sufficient. */
static int native_case350(int mode){
#if defined(__aarch64__) && (defined(__clang__) || defined(__GNUC__))
 typedef u32 lanes2 __attribute__((vector_size(8)));
 const lanes2 a={1u,0x807fffffu},b={0x80000000u,0x7f800000u};
 lanes2 native; CPU c;memset(&c,0,sizeof c);
 memcpy(c.v[1].s,&a,sizeof a);memcpy(c.v[2].s,&b,sizeof b);
 c.v[0].d[1]=~(u64)0;
 feclearexcept(FE_ALL_EXCEPT);
 __asm__ volatile("faddp %0.2s, %1.2s, %2.2s" : "=w"(native) : "w"(a),"w"(b));
 int expected_flags=fetestexcept(FE_ALL_EXCEPT);
 feclearexcept(FE_ALL_EXCEPT);cases[0].fn(&c);
 int actual_flags=fetestexcept(FE_ALL_EXCEPT);
 if(memcmp(c.v[0].s,&native,sizeof native) || c.v[0].d[1] || actual_flags!=expected_flags){
  fprintf(stderr,"ARM FADDP case 350, mode=%x: native %08x,%08x flags=%x; generated %08x,%08x high=%llx flags=%x\n",
    mode,native[0],native[1],expected_flags,c.v[0].s[0],c.v[0].s[1],(unsigned long long)c.v[0].d[1],actual_flags);
  return 0;
 }
#else
 (void)mode;
#endif
 return 1;
}
int main(void){u32 count=0;const int modes[]={FE_TONEAREST,FE_UPWARD,FE_DOWNWARD,FE_TOWARDZERO};
 for(int k=0;k<4;k++){if(fesetround(modes[k]))return 3;if(!native_case350(modes[k]))return 2;
 for(unsigned t=0;t<1100;t++)for(unsigned j=0;j<sizeof cases/sizeof cases[0];j++){
  CPU c;memset(&c,0,sizeof c);c.fpsr=rnd();c.fpcr=rnd();c.n=rnd()&1;c.z=rnd()&1;c.cf=rnd()&1;c.vf=rnd()&1;
  for(unsigned i=0;i<32;i++){c.x[i]=rnd();for(unsigned f=0;f<4;f++){u32 r=rnd();c.v[i].s[f]=(t&1)?r:edge[r%(sizeof edge/sizeof edge[0])];}}
  CPU ref,val;memcpy(&ref,&c,sizeof c);memcpy(&val,&c,sizeof c);
  feclearexcept(FE_ALL_EXCEPT);if(!swr_simd(&ref,0,cases[j].w))return 5;int e=fetestexcept(FE_ALL_EXCEPT);
  feclearexcept(FE_ALL_EXCEPT);cases[j].fn(&val);int h=fetestexcept(FE_ALL_EXCEPT);
  if(memcmp(&ref,&val,sizeof c)||e!=h){
   unsigned w=cases[j].w,rd=w&31,rn=(w>>5)&31,rm=(w>>16)&31;
   fprintf(stderr,"case %u w=%08x mode=%d: inputs %08x,%08x and %08x,%08x; generic %08x,%08x flags=%x; static %08x,%08x flags=%x\n",
     count,w,modes[k],c.v[rn].s[0],c.v[rn].s[1],c.v[rm].s[0],c.v[rm].s[1],ref.v[rd].s[0],ref.v[rd].s[1],e,val.v[rd].s[0],val.v[rd].s[1],h);
   return 2;
  }count++;
 }
 }
 fesetround(FE_TONEAREST);printf("PASS %u complete generated-vs-generic CPU-state/exception cases in four rounding modes; both widths and register aliases\n",count);return 0;
}
