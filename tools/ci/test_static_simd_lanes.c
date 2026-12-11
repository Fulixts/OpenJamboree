/* No game data. Compare the actual generated static operation against the interpreter's
   shared AdvSIMD implementation. Preserve input aliases, upper lanes, FPSR/NZCV and the
   host floating-point exceptions under each supported rounding mode. */
#include "cpu.h"
#include <stdio.h>
#include <fenv.h>
#include "static_lane_cases.inc"

static unsigned random_state=0x8763421u;static u32 rnd(void){random_state^=random_state<<13;random_state^=random_state>>17;random_state^=random_state<<5;return random_state;}
static const u32 edge[]={0,0x80000000u,1,0x80000001u,0x007fffffu,0x00800000u,0x807fffffu,0x3f800000u,0xbf800000u,0x3f800001u,0x33800000u,0x7f7fffffu,0xff7fffffu,0x7f800000u,0xff800000u,0x7f800001u,0x7fc000a5u,0xff800feeu,0xffc00042u};
int main(void){u32 count=0;const int modes[]={FE_TONEAREST,FE_UPWARD,FE_DOWNWARD,FE_TOWARDZERO};
 for(int k=0;k<4;k++){if(fesetround(modes[k]))return 3;
 for(unsigned t=0;t<1100;t++)for(unsigned j=0;j<sizeof cases/sizeof cases[0];j++){
  CPU c;memset(&c,0,sizeof c);c.fpsr=rnd();c.fpcr=rnd();c.n=rnd()&1;c.z=rnd()&1;c.cf=rnd()&1;c.vf=rnd()&1;
  for(unsigned i=0;i<32;i++){c.x[i]=rnd();for(unsigned f=0;f<4;f++){u32 r=rnd();c.v[i].s[f]=(t&1)?r:edge[r%(sizeof edge/sizeof edge[0])];}}
  CPU ref,val;memcpy(&ref,&c,sizeof c);memcpy(&val,&c,sizeof c);
  feclearexcept(FE_ALL_EXCEPT);if(!swr_simd(&ref,0,cases[j].w))return 5;int e=fetestexcept(FE_ALL_EXCEPT);
  feclearexcept(FE_ALL_EXCEPT);cases[j].fn(&val);int h=fetestexcept(FE_ALL_EXCEPT);
  if(memcmp(&ref,&val,sizeof c)||e!=h){fprintf(stderr,"generated semantic state/exception mismatch on case %u\n",count);return 2;}count++;
 }
 }
 fesetround(FE_TONEAREST);printf("PASS %u complete generated-vs-generic CPU-state/exception cases in four rounding modes; both widths and register aliases\n",count);return 0;
}
