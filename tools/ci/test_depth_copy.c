/* Depth blits use texel origins, not minimum-size allocation dimensions. */
#include <assert.h>
#include "render_scale.h"
int main(void){
  unsigned so=99, ds=99;
  assert(swr_scaled_copy_axis(0,640,0,640,640,1.f,&so,&ds)==640 && so==0 && ds==0);
  assert(swr_scaled_copy_axis(0,640,2,640,640,0.5f,&so,&ds)==319 && so==0 && ds==1);
  assert(swr_scaled_copy_axis(1,10,2,10,3,0.5f,&so,&ds)==1 && so==1 && ds==1);
  assert(swr_scaled_copy_axis(1,10,1,10,1,0.5f,&so,&ds)==0);
  assert(swr_scaled_copy_axis(0,1,0,1,1,0.25f,&so,&ds)==1);
  assert(swr_scaled_copy_axis(640,640,0,640,1,1.f,&so,&ds)==0);
  const float scales[]={0.25f,0.5f,0.75f,1.f,1.25f,1.5f,2.f,4.f};
  for(unsigned j=0;j<sizeof scales/sizeof scales[0];j++)
    for(unsigned s=0;s<16;s++) for(unsigned d=0;d<14;d++) for(unsigned n=0;n<=18;n++){
      unsigned w=swr_scaled_copy_axis(s,16,d,14,n,scales[j],&so,&ds);
      if(w){ assert(so+w<=swr_scaled_dim(16,scales[j])); assert(ds+w<=swr_scaled_dim(14,scales[j])); }
    }
  return 0;
}
