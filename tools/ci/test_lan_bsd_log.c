/* SwitchRecomp - Copyright 2026 MZ Labs. AGPL v3; see LICENSE.txt and NOTICE.txt.
   Exercise the actual bsd:u service wrapper, IPC replies and socket implementation on local UDP. */
#include <assert.h>
#include <arpa/inet.h>
#include <stdarg.h>
#include <unistd.h>
#include "../../runtime/svc_core.c"

static u8 guest[256];
u8* g_mem=guest;
static unsigned result_lines, empty_lines, other_lines;
static char last_result[128];

void __wrap_logf_(int lvl,const char* fmt,...){
  char msg[256]; va_list ap; va_start(ap,fmt);
  vsnprintf(msg,sizeof msg,fmt,ap); va_end(ap); (void)lvl;
  unsigned cmd,err; int ret;
  if(sscanf(msg,"lan: bsd cmd %u -> %d errno %u",&cmd,&ret,&err)==3){
    ++result_lines;
    if(cmd==9 && ret==-1 && err==11) ++empty_lines;
    snprintf(last_result,sizeof last_result,"lan: bsd cmd %u -> %d errno %u",cmd,ret,err);
  } else ++other_lines;
}
/* Unrelated online modes are never used; sockets are bound exclusively to loopback. */
void grpc_status_dump(void){ abort(); }
void online_server_start(void){ abort(); }
void __wrap_ipc_backtrace(IpcCtx* c){ (void)c; abort(); }
const char* ini_value(const char* key,const char* fallback){ (void)key; return fallback; }

static IpcCtx ctx;
enum { INPUT=16, DATA=64, SOURCE=96 };
static void call(u32 cmd,u32 p0,u32 p1,u32 p2){
  u32 raw[]={p0,p1,p2,0};
  memset(&ctx,0,sizeof ctx); ctx.cmd=cmd; ctx.raw=(const u8*)raw; ctx.raw_size=sizeof raw;
  ctx.na=1; ctx.a[0]=(IpcBuf){INPUT,16,0};
  ctx.nb=2; ctx.b[0]=(IpcBuf){DATA,16,0}; ctx.b[1]=(IpcBuf){SOURCE,16,0};
  assert(bsd_disp(NULL,&ctx)==0); ctx.raw=NULL;
}
static u32 word(unsigned i){ u32 v; assert(4*i+4<=ctx.out_size); memcpy(&v,ctx.out+4*i,4); return v; }
static void reply(int ret,u32 err,unsigned size){ assert(ctx.out_size==size && (i32)word(0)==ret && word(1)==err); }
static void logged(const char* expect){ assert(strcmp(last_result,expect)==0); }
static u32 udp(u32 type){
  call(2,2,type,0); assert(ctx.out_size==8 && (i32)word(0)>=3 && word(1)==0);
  return word(0);
}
int main(void){
  /* Keep a failure with an unexpected socket behavior bounded too. */
  alarm(10);
  u32 nb=udp(2|0x20000000u), blocking=udp(2);
  const u8 loopback[16]={16,2,0,0,127,0,0,1};
  memcpy(guest+INPUT,loopback,sizeof loopback);
  call(13,nb,0,0); reply(0,0,8);
  call(13,blocking,0,0); reply(0,0,8);
  unsigned old=result_lines;
  for(unsigned i=0;i<50000;++i){
    /* Alternate nonblocking sockets and per-call MSG_DONTWAIT on a blocking socket. */
    call(9,(i&1)?blocking:nb,(i&1)?0x80:0,0); reply(-1,11,12); assert(word(2)==0);
  }
  if(result_lines!=old || empty_lines!=0){
    fprintf(stderr,"empty nonblocking RecvFrom: %u result lines for 50000 polls\n",result_lines-old);
    return 1;
  }
  /* A real blocking receive timeout can have the exact same guest errno on Linux: keep its line. */
  struct timeval timeout={0,20000}; assert(sizeof timeout==16); memcpy(guest+INPUT,&timeout,16);
  call(21,blocking,0xffff,0x1006); reply(0,0,8);
  call(9,blocking,0,0); reply(-1,11,12); assert(word(2)==0 && empty_lines==1);
  logged("lan: bsd cmd 9 -> -1 errno 11");
  /* A different command and a bad descriptor must still report their original result. */
  call(8,nb,0,0); reply(-1,11,8); logged("lan: bsd cmd 8 -> -1 errno 11");
  call(9,~0u,0x80,0); reply(-1,9,12); assert(word(2)==0); logged("lan: bsd cmd 9 -> -1 errno 9");
  /* The receiver gets the sender's data and address, including a valid zero-length datagram. */
  call(16,nb,0,0); reply(0,0,12); assert(word(2)==16 && !memcmp(guest+DATA+4,loopback+4,4));
  struct sockaddr_in addr={0}; addr.sin_family=AF_INET;
  memcpy(&addr.sin_port,guest+DATA+2,2); memcpy(&addr.sin_addr,loopback+4,4);
  int tx=socket(AF_INET,SOCK_DGRAM,0); assert(tx>=0 && addr.sin_port!=0);
  assert(sendto(tx,"ok",2,0,(struct sockaddr*)&addr,sizeof addr)==2);
  call(9,nb,0,0); reply(2,0,12); assert(word(2)==16 && !memcmp(guest+DATA,"ok",2));
  assert(!memcmp(guest+SOURCE+4,loopback+4,4)); logged("lan: bsd cmd 9 -> 2 errno 0");
  assert(sendto(tx,"",0,0,(struct sockaddr*)&addr,sizeof addr)==0);
  call(9,nb,0,0); reply(0,0,12); assert(word(2)==16); logged("lan: bsd cmd 9 -> 0 errno 0");
  assert(close(tx)==0);
  call(26,nb,0,0); reply(0,0,8);
  call(26,blocking,0,0); reply(0,0,8);
  assert(other_lines!=0); /* The separate bounded command trace is still active. */
  puts("bsd:u: 50000 normal empty polls quiet; timeout, errors, payload and empty datagram preserved");
  return 0;
}
