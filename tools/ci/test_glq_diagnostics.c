/* SwitchRecomp - Copyright 2026 MZ Labs
   Licensed under the GNU Affero General Public License v3.0, see LICENSE.txt and NOTICE.txt.
   Forks and derived works have to keep the credit to SwitchRecomp by MZ Labs and the startup screen. */
/* The producers below build real queue records. Call into fake GL functions (never a driver or a GPU)
   and snapshot the same report used by the watchdog and crash handlers while a record is active. */
#include <assert.h>
#include "glq.c"
extern void APIENTRY q_glDrawElementsInstancedBaseVertexBaseInstance(GLenum,GLsizei,GLenum,const void*,GLsizei,GLint,GLuint);
extern void (APIENTRY *r_glDrawElementsInstancedBaseVertexBaseInstance)(GLenum,GLsizei,GLenum,const void*,GLsizei,GLint,GLuint);
static const char* expected;
static int replayed, checked, explicit_finishes;
static int inside_explicit;
u64 g_gl_check_until;
static u64 tick=3000000;
u64 plat_ns(void){ return tick; }
int plat_addr_module(u64 addr,char* name,int cap,u64* off){ assert(addr); snprintf(name,cap,"runtime"); *off=0xab; return 1; }
void pm_lock(PMutex* m){ (void)m; }
void pm_unlock(PMutex* m){ (void)m; }
void pc_signal(PCond* c){ (void)c; }
void pc_broadcast(PCond* c){ (void)c; }
void plat_sleep_ns(i64 ns){ (void)ns; abort(); }
void logf_(int level,const char* fmt,...){ (void)level; (void)fmt; }
static void inspect(void){
  char msg[256];
  assert(glq_stall_report(msg,sizeof msg)==0);
  assert(strstr(msg,"(call at runtime+ab)") && strstr(msg,expected));
  assert(strstr(msg,"(glGetError)")); /* what the producer is waiting on is not the active operation */
  replayed++;
}
static void APIENTRY draw(GLenum a,GLsizei b,GLenum c,const void* d,GLsizei e,GLint f,GLuint g){
  (void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g; inspect();
}
static void APIENTRY bind_buffer(GLenum a,GLuint b){ (void)a;(void)b; inspect(); }
static void APIENTRY finish(void){
  char msg[256]; int phase=glq_stall_report(msg,sizeof msg);
  if(inside_explicit){ assert(phase==0 && !strstr(msg,"queued operation:")); explicit_finishes++; }
  else {
    assert(phase==1 && strstr(msg,expected) && strstr(msg,"(glGetError)"));
    assert(replayed==1); checked++;
  }
}
static void do_explicit_finish(void* p){ (void)p; inside_explicit=1; r_glFinish(); inside_explicit=0; }
static void unknown(void* p){ (void)p; }
static void replay(void){
  QHdr* hd=(QHdr*)(g_q+g_qt);
  assert(g_qt<g_qh); g_batch_t0=1000000; q_replay_one(hd); g_qt+=hd->size;
}
int main(void){
  char msg[256];
  g_q=calloc(1,4096); assert(g_q); g_active=1; g_wait_t0=2000000; g_wait_name="glGetError";
  r_glDrawElementsInstancedBaseVertexBaseInstance=draw; r_glBindBuffer=bind_buffer; r_glFinish=finish;
  g_gl_check_until=tick+1;
  expected="queued operation: glDrawElementsInstancedBaseVertexBaseInstance";
  q_glDrawElementsInstancedBaseVertexBaseInstance(GL_TRIANGLES,3,GL_UNSIGNED_SHORT,NULL,1,0,0); replay();
  assert(checked==1 && glq_stall_report(msg,sizeof msg)==0);
  g_gl_check_until=tick;   /* expired: the next draw/bind must not perform an automatic finish */
  expected="queued operation: glBindBuffer"; q_glBindBuffer(GL_ARRAY_BUFFER,5); replay();
  assert(replayed==2 && checked==1);
  g_gl_check_until=0; /* explicit finish via a genuine synchronous queue record, not the automatic check */
  QSync sync={do_explicit_finish,NULL,0}; QSync* arg=&sync;
  QHdr explicit_hdr={0,0,q_sync_ex,&arg}; q_replay_one(&explicit_hdr);
  assert(sync.done==1 && explicit_finishes==1 && checked==1);
  g_cur_ex=unknown; glq_stall_report(msg,sizeof msg);
  assert(strstr(msg,"call at runtime+ab") && !strstr(msg,"queued operation:"));
  g_cur_ex=NULL; glq_stall_report(msg,sizeof msg);
  assert(strstr(msg,"in a batch") && !strstr(msg,"call at") && !strstr(msg,"queued operation:"));
  g_batch_t0=0; g_wait_t0=0; g_cur_ex=unknown; glq_stall_report(msg,sizeof msg);
  assert(strstr(msg,"idle") && !strstr(msg,"call at"));
  g_qh++; glq_stall_report(msg,sizeof msg); assert(strstr(msg,"waiting for the driver lock"));
  for(size_t n=0;n<48;n++){
    char buf[50]; memset(buf,'!',sizeof buf); g_batch_t0=1000000;
    glq_stall_report(buf+1,n);
    assert(buf[0]=='!' && buf[n+1]=='!' && (!n || memchr(buf+1,0,n)));
  }
  free(g_q); puts("Queued GL diagnostic labels OK (fake driver, real queue records)."); return 0;
}
