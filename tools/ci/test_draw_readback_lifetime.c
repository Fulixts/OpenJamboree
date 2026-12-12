/* SwitchRecomp - Copyright 2026 MZ Labs
   Licensed under the GNU Affero General Public License v3.0, see LICENSE.txt and NOTICE.txt.
   Forks and derived works have to keep the credit to SwitchRecomp by MZ Labs and the startup screen. */
/* Use the production draw-writeback, staging, and fence retirement routines. The fake GL
   callbacks below only copy numbered words and record order. No GPU or game assets needed. */
#include <assert.h>
#include "gpu_gl.c"

enum { N=2048, STAGE_A=N, STAGE_B=N+1, STAGE_BYTES=1<<20 };
static u32 guest[N], copied[N], deleted[N], seq, done, issued, early, finishes, fences;
static u8 staging[2][STAGE_BYTES];
static GLuint read_name, write_name;
static int polling;
static u32 fence_points[16];
u8* g_mem=(u8*)guest;
u64 g_title_id;
u32 g_submit_epoch;
void logf_(int level,const char* fmt,...){ (void)level;(void)fmt; }
u64 plat_ns(void){return 1;}
void* glq_proc(const char* n){ (void)n;return NULL; }
u8* gmem_ptr(u64 a,u64 n){assert(a+n<=sizeof guest);return g_mem+a;}
int gmem_write(u64 a,const void* b,u64 n){memcpy(gmem_ptr(a,n),b,n);return 1;}
void gpu_mem_written(u64 a,u64 n){(void)a;(void)n;}
void syncpt_incr(u32 id){(void)id;assert(0);}
void gpu_sem_reduce(u64 a,u32 b,u32 c,int d){(void)a;(void)b;(void)c;(void)d;assert(0);}
static void APIENTRY barrier(GLbitfield mask){(void)mask;}
static void APIENTRY flush(void){}
static void APIENTRY finish(void){done=seq;finishes++;}
static void APIENTRY bind(GLenum t,GLuint b){
  if(t==GL_COPY_READ_BUFFER) read_name=b;
  else {assert(t==GL_COPY_WRITE_BUFFER);write_name=b;}
}
static void APIENTRY copy(GLenum r,GLenum w,GLintptr a,GLintptr b,GLsizeiptr n){
  assert(r==GL_COPY_READ_BUFFER && w==GL_COPY_WRITE_BUFFER && a==0 && b>=0 && n==4 && b+n<=STAGE_BYTES);
  assert(read_name && read_name<N && (write_name==STAGE_A || write_name==STAGE_B));
  assert(!deleted[read_name]); u32 value=read_name;
  memcpy(staging[write_name-STAGE_A]+b,&value,sizeof value);
  copied[read_name]=++seq;
}
static void APIENTRY del(GLsizei n,const GLuint* ids){
  for(GLsizei i=0;i<n;i++){
    GLuint id=ids[i]; assert(id && id<N && copied[id] && !deleted[id]);
    if(copied[id]>done) early++;
    deleted[id]=1;
  }
}
static GLsync APIENTRY fence(GLenum c,GLbitfield f){
  assert(c==GL_SYNC_GPU_COMMANDS_COMPLETE && !f && fences<16);
  fence_points[fences]=seq;return (GLsync)&fence_points[fences++];
}
static GLenum APIENTRY waitfor(GLsync f,GLbitfield flags,GLuint64 ns){
  assert(f && flags==GL_SYNC_FLUSH_COMMANDS_BIT); if(polling && !ns)return GL_TIMEOUT_EXPIRED;
  done=*(const u32*)f; return GL_CONDITION_SATISFIED;
}
static void APIENTRY ds(GLsync f){assert(f);}
static GLuint next(void){assert(issued+1<N);return ++issued;}
static void draw(int n){
  assert(n>0 && n<=24 && !g_ngw);
  for(int i=0;i<n;i++){GLuint id=next();
    g_sbuf[i/8][i%8]=id;g_gw[i].buf=id;g_gw[i].size=4;g_gw[i].addr=id*4;g_gw[i].slot=i/8;
  }
  g_ngw=n; gbuf_writeback();
  for(int i=0;i<n;i++)assert(!g_sbuf[i/8][i%8]);
}
static void complete(void){
  cs_kick_async(); assert(g_cs_fl.fence);
  polling=1; cs_complete(0); assert(g_cs_fl.fence); /* no signal: keep this batch */
  polling=0; cs_complete(1); assert(!g_cs_fl.fence);
}
int main(int argc,char** argv){
  int immediate=argc==2 && !strcmp(argv[1],"immediate"); assert(argc==1 || immediate);
  g_cs_stage=STAGE_A;g_cs_stage_cap=STAGE_BYTES;g_cs_stage_map=staging[0];
  g_cs_fl.buf=STAGE_B;g_cs_fl.cap=STAGE_BYTES;g_cs_fl.map=staging[1];
  p_glMemoryBarrier=barrier;p_glBindBuffer=bind;p_glCopyBufferSubData=copy;p_glDeleteBuffers=del;
  p_glFinish=finish;p_glFlush=flush;p_fs=fence;p_cws=waitfor;p_ds=ds;
  for(int i=0;i<3;i++)g_gw_full[i]=1;

  draw(24);draw(24);draw(16);assert(early==(immediate?64u:0u));draw(1);
  if(early!=(immediate?65u:0u)){
    fprintf(stderr,"65 draw buffers queued before a fence: %u released early (expected %u)\n",early,immediate?65u:0u);return 1;
  }
  for(int i=65;i<256;i++)draw(1);
  cs_kick_async();assert(g_cs_fl.fence);polling=1;cs_complete(0);assert(g_cs_fl.fence);
  for(GLuint i=1;i<=issued;i++)assert(deleted[i]==(u32)immediate && !guest[i]);
  draw(3);polling=0;cs_complete(1);
  for(GLuint i=1;i<=256;i++)assert(deleted[i] && guest[i]==i);
  for(GLuint i=257;i<=259;i++)assert(deleted[i]==(u32)immediate && !guest[i]);
  complete();
  /* A 24-source draw crosses the 256-copy staging boundary after source 23.
     The first 23 completed copies may still have names waiting to be retired.
     Fill the new batch, then roll over again, mixing draw and compute inputs. */
  const GLuint compute_start=issued+1;
  for(int i=0;i<233;i++){GLuint id=next();cs_stage_push(id,4,id*4,0,0);}
  draw(24);for(int i=0;i<255;i++)draw(1);draw(24);complete();
  for(GLuint i=1;i<=issued;i++){
    int compute=i>=compute_start && i<compute_start+233;
    assert(guest[i]==i && deleted[i]==(u32)!compute);
  }
  assert(!finishes && fences==5);
  if(immediate) assert(early>=65 && early<=issued-233); /* a mid-draw flush can complete some immediate deletes */
  else assert(!early);
  printf("%u copies, %u draw sources, %u submitted fences, %u early releases (%s).\n",seq,issued-233,fences,early,immediate?"explicit immediate":"default");
  return 0;
}
