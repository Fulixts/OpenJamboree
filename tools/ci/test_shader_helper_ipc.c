/* Actual Windows child and pipes; no GL device, generated shader, game or intentional exception.
   The child returns the reserved exception code to simulate that outcome. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include "shader_helper_result.h"
int shp_init(const char* id);
int shp_main(void);
int shp_compile(int,int,unsigned,const char*,const char*,unsigned*,void**,unsigned*,char*,int);
#define MAGIC 0x48525753u
static const char fixture_id[]="test-vendor|test-renderer|test-version";
static int transfer(HANDLE h,void* data,DWORD n,int write){
  unsigned char* ptr=data;
  while(n){DWORD got=0;if(!(write?WriteFile(h,ptr,n,&got,NULL):ReadFile(h,ptr,n,&got,NULL)) || !got)return 0;ptr+=got;n-=got;}return 1;
}
static int child(void){
  HANDLE in=GetStdHandle(STD_INPUT_HANDLE),out=GetStdHandle(STD_OUTPUT_HANDLE);
  unsigned h[3]={MAGIC,1,sizeof fixture_id-1};
  if(!transfer(out,h,sizeof h,1)||!transfer(out,(void*)fixture_id,sizeof fixture_id-1,1))return 3;
  for(;;){
    unsigned rq[5];char arg[64]={0};
    if(!transfer(in,rq,sizeof rq,0))return 0;
    if(rq[0]!=MAGIC||rq[3]>=sizeof arg||rq[4]||!transfer(in,arg,rq[3],0))return 3;
    if(!strcmp(arg,"deadline")){Sleep(1500);continue;}
    if(!strcmp(arg,"broken")){CloseHandle(out);Sleep(1500);return 0;}
    if(!strcmp(arg,"clean-exit"))return 0;
    if(!strcmp(arg,"other-exit"))return 37;
    if(!strcmp(arg,"exception-tag")){ExitProcess(SHP_EXCEPTION_EXIT);}
    if(!strcmp(arg,"reply-then-fault")){unsigned rp[3]={1,7,4};transfer(out,rp,sizeof rp,1);ExitProcess(SHP_EXCEPTION_EXIT);}
    if(!strcmp(arg,"bad-protocol")){unsigned rp[3]={1,2,0};transfer(out,rp,sizeof rp,1);continue;}
    if(!strcmp(arg,"reject")){char msg[]="no program";unsigned rp[3]={0,0,sizeof msg-1};transfer(out,rp,sizeof rp,1);transfer(out,msg,sizeof msg-1,1);continue;}
    {unsigned rp[3]={1,7,4},bin=12345;if(!transfer(out,rp,sizeof rp,1)||!transfer(out,&bin,4,1))return 0;}
  }
}
static int check(const char* name,int want){
  unsigned fmt=0,n=0;void* data=NULL;char log[100]={0};
  int got=shp_compile(0,1,0,name,NULL,&fmt,&data,&n,log,sizeof log);
  if(got!=want){fprintf(stderr,"%s: expected %d, got %d\n",name,want,got);free(data);return 0;}
  if(got==SHP_COMPILED){assert(fmt==7 && n==4 && data);assert(*(unsigned*)data==12345);}
  if(got==SHP_REJECTED)assert(!strcmp(log,"no program"));
  else if(got!=SHP_COMPILED)assert(!data);
  free(data);return 1;
}
int main(int argc,char** argv){
  if(argc==2 && !strcmp(argv[1],"--shader-helper"))
    return getenv("SWR_TEST_REAL_SHADER_HELPER")?shp_main():child();
  if(argc==3 && !strcmp(argv[1],"--real-opengl")){
    const char* shader="#version 440 core\nlayout(location=0) out vec4 color;\nvoid main(){ color=vec4(0.3,0.4,0.5,1.0); }\n";
    unsigned fmt=0,n=0;void* bin=NULL;char log[256]={0};
    _putenv_s("SWR_TEST_REAL_SHADER_HELPER","1");
    if(shp_init(argv[2])!=0){fprintf(stderr,"OpenGL adapter/context did not match\n");return 2;}
    int result=shp_compile(0,1,0x8B30,shader,NULL,&fmt,&bin,&n,log,sizeof log);
    int ok=result==SHP_COMPILED && fmt && n && bin;free(bin);
    if(!ok){fprintf(stderr,"synthetic GL shader returned %d\n",result);return 3;}
    printf("real isolated OpenGL helper: valid %u-byte result\n",n);return 0;
  }
  _putenv_s("SWR_TEST_REAL_SHADER_HELPER","");
  assert(shp_init(fixture_id)==0);
  assert(check("ok",SHP_COMPILED));assert(check("reject",SHP_REJECTED));
  assert(check("deadline",SHP_DEADLINE));assert(check("ok",SHP_COMPILED));
  assert(check("broken",SHP_TRANSPORT));assert(check("clean-exit",SHP_UNEXPECTED_EXIT));
  assert(check("other-exit",SHP_UNEXPECTED_EXIT));assert(check("exception-tag",SHP_EXCEPTION));
  assert(check("reply-then-fault",SHP_UNEXPECTED_EXIT));
  assert(check("bad-protocol",SHP_TRANSPORT));assert(check("ok",SHP_COMPILED));
  assert(!shp_permanent_fault(SHP_EXCEPTION,1));assert(!shp_permanent_fault(SHP_EXCEPTION,2));
  assert(!shp_permanent_fault(SHP_DEADLINE,3));assert(!shp_permanent_fault(SHP_TRANSPORT,2));
  assert(!shp_permanent_fault(SHP_UNEXPECTED_EXIT,3));assert(shp_permanent_fault(SHP_EXCEPTION,3));
  { ShpDeferred d={0},fresh={0};
    assert(!shp_deferred(&d,7,0));assert(shp_deferred(&d,7,1));assert(shp_deferred(&d,7,0));
    assert(shp_deferred(&d,7+SHP_DEFERRED_CAP,1));assert(shp_deferred(&d,7+SHP_DEFERRED_CAP,0));
    assert(!shp_deferred(&fresh,7,0));assert(!shp_deferred(&d,0,1));
    for(unsigned i=1;i<=SHP_DEFERRED_CAP;i++) shp_deferred(&d,i,1);
    assert(!shp_deferred(&d,987654,1)); /* full bounded cache, no spin and no global disable */
  }
  puts("shader helper IPC classification passed");return 0;
}
