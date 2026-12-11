/* SwitchRecomp - Copyright 2026 MZ Labs
   Licensed under the GNU Affero General Public License v3.0, see LICENSE.txt and NOTICE.txt.
   Forks and derived works have to keep the credit to SwitchRecomp by MZ Labs and the startup screen. */
/* Synthetic only: deterministic ownership, bounded capacity, filesystem failures and abrupt process exit. */

#include <stdint.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <errno.h>
typedef uint64_t u64;typedef int64_t i64;typedef uint8_t u8;
typedef void(*PF)(void*);
static int no_thread,fail_alloc;static int gate,entered,fail_mode;static const char* root;
#ifdef _WIN32
#include <windows.h>
#include <process.h>
typedef SRWLOCK PMutex;typedef CONDITION_VARIABLE PCond;
static void pm_init(PMutex* m){InitializeSRWLock(m);}static void pm_lock(PMutex* m){AcquireSRWLockExclusive(m);}static void pm_unlock(PMutex* m){ReleaseSRWLockExclusive(m);}
static void pc_init(PCond* c){InitializeConditionVariable(c);}static void pc_signal(PCond* c){WakeConditionVariable(c);}static void pc_broadcast(PCond* c){WakeAllConditionVariable(c);}
static void pc_wait(PCond*c,PMutex*m,i64 ns){SleepConditionVariableSRW(c,m,(DWORD)(ns/1000000+1),0);}
static u64 plat_ns(void){LARGE_INTEGER a,f;QueryPerformanceCounter(&a);QueryPerformanceFrequency(&f);return (u64)(a.QuadPart/f.QuadPart)*1000000000ull+(a.QuadPart%f.QuadPart)*1000000000ull/f.QuadPart;}
static void pause_ms(void){Sleep(1);}
#else
#include <pthread.h>
#include <unistd.h>
typedef pthread_mutex_t PMutex;typedef pthread_cond_t PCond;
static void pm_init(PMutex*m){pthread_mutex_init(m,0);}static void pm_lock(PMutex*m){pthread_mutex_lock(m);}static void pm_unlock(PMutex*m){pthread_mutex_unlock(m);}
static void pc_init(PCond*c){pthread_cond_init(c,0);}static void pc_signal(PCond*c){pthread_cond_signal(c);}static void pc_broadcast(PCond*c){pthread_cond_broadcast(c);}
static void pc_wait(PCond*c,PMutex*m,i64 ns){struct timespec ts;clock_gettime(CLOCK_REALTIME,&ts);ts.tv_sec+=ns/1000000000;ts.tv_nsec+=ns%1000000000;if(ts.tv_nsec>=1000000000){ts.tv_sec++;ts.tv_nsec-=1000000000;}pthread_cond_timedwait(c,m,&ts);}
static u64 plat_ns(void){struct timespec s;clock_gettime(CLOCK_MONOTONIC,&s);return (u64)s.tv_sec*1000000000+s.tv_nsec;}
static void pause_ms(void){struct timespec s={0,1000000};nanosleep(&s,0);}
#endif
typedef struct {PF f;void*a;} Start;
#ifdef _WIN32
static unsigned __stdcall thunk(void* p){Start s=*(Start*)p;free(p);s.f(s.a);return 0;}
#else
static void* thunk(void* p){Start s=*(Start*)p;free(p);s.f(s.a);return NULL;}
#endif
static int plat_thread(PF f,void*a,size_t sz){(void)sz;if(no_thread)return -1;Start*p=malloc(sizeof*p);assert(p);*p=(Start){f,a};
#ifdef _WIN32
uintptr_t h=_beginthreadex(NULL,0,thunk,p,0,NULL);assert(h);CloseHandle((HANDLE)h);
#else
pthread_t x;assert(!pthread_create(&x,0,thunk,p));pthread_detach(x);
#endif
return 0;}
static void plat_thread_low_priority(void){}
static void* fake_alloc(size_t n){return fail_alloc?NULL:malloc(n);}
#define TCQ_SLOTS 3u
#define TCQ_BUDGET 16u
#define TCQ_ALLOC fake_alloc
static void texcache_path(u64 k,char* p,size_t n,int ignored){(void)ignored;snprintf(p,n,"%s/t%llu.bc3",root,(unsigned long long)k);}
/* Deterministic slow disk for this subprocess only; release even on failure. */
static void test_slow_disk(void){
 u64 start=plat_ns();__atomic_store_n(&entered,1,__ATOMIC_RELEASE);
 while(plat_ns()-start<5000000000ull)pause_ms();
}
static size_t op_write(const void*b,size_t z,size_t n,FILE*f){
 if(fail_mode==5){
#ifdef _WIN32
  _lock_file(f);test_slow_disk();_unlock_file(f);
#else
  flockfile(f);test_slow_disk();funlockfile(f);
#endif
 }
 if(fail_mode==1)n/=2;return fwrite(b,z,n,f);
}
static int op_close(FILE*f){int r=fclose(f);return fail_mode==2?EOF:r;}
#ifdef _WIN32
#include <io.h>
#define native_write _write
#define native_close _close
#else
#define native_write write
#define native_close close
#endif
static i64 op_fd_write(int fd,const void*p,unsigned n){
 static int did_interrupt;
 if(fail_mode==6&&!did_interrupt++){errno=EINTR;return -1;}
 if(fail_mode==7){errno=ENOSPC;return -1;}
 if(fail_mode==5)test_slow_disk();
 if(fail_mode==1)n/=2;
 return native_write(fd,p,n);
}
static int op_fd_close(int fd){int r=native_close(fd);return fail_mode==2?-1:r;}
#define TCQ_WRITE_FD op_fd_write
#define TCQ_CLOSE_FD op_fd_close
static int op_rename(const char*a,const char*b){if(fail_mode==3){errno=EACCES;return-1;}if(fail_mode==4)_Exit(88);return rename(a,b);}
#define fwrite op_write
#define fclose op_close
#define rename op_rename

#include "texture_cache_writer.h"
#undef fwrite
#undef fclose
#undef rename
static int texcache_write_sync(u64 k,const u8* b,size_t n){char path[1400];texcache_path(k,path,sizeof path,1);return tcq_publish(path,b,n);}
static int order[32],oc;static u8 payload[32];
static int slow_write(u64 k,const u8*b,size_t n){(void)n;__atomic_store_n(&entered,1,__ATOMIC_RELEASE);while(__atomic_load_n(&gate,__ATOMIC_ACQUIRE))pause_ms();order[oc++]=(int)k;payload[k]=b[0];return k!=3;}
int main(int argc,char**argv){assert(argc>=3);root=argv[1];if(!strcmp(argv[2],"file")){assert(argc==5||argc==6);fail_mode=atoi(argv[3]);u8 buf[19];memset(buf,(u8)atoi(argv[4]),sizeof buf);return texcache_write_sync(argc==6?(u64)atoi(argv[5]):99u,buf,sizeof buf)?0:9;}
if(!strcmp(argv[2],"deadline")){
  char path[1500];snprintf(path,sizeof path,"%s/normal.log",root);FILE* log=fopen(path,"wb");assert(log);
  snprintf(path,sizeof path,"%s/normal.save",root);FILE* save=fopen(path,"wb");assert(save);
  assert(fputs("exit log",log)>=0&&fputs("save data",save)>=0);
  TcQ disk={0};u8 bytes[8]={0};fail_mode=5;tcq_init(&disk,texcache_write_sync);tcq_store(&disk,141,bytes,sizeof bytes);
  u64 entered_at=plat_ns();while(!__atomic_load_n(&entered,__ATOMIC_ACQUIRE)){if(plat_ns()-entered_at>4000000000ull)_Exit(23);pause_ms();}
  u64 start=plat_ns();if(tcq_close(&disk,1500000000ull))_Exit(24);
  /* Leave the ordinary process flush intact: log/save must arrive without joining the optional write. */
  if(fflush(NULL))_Exit(25);
  u64 elapsed=plat_ns()-start;fprintf(stderr,"cache-deadline exit: %.0f ms\n",elapsed/1000000.0);
  _Exit(elapsed>=1200000000ull&&elapsed<3900000000ull?0:26);
 }
 if(!strcmp(argv[2],"diskqueue")){
  assert(argc==4);TcQ disk={0};tcq_init(&disk,texcache_write_sync);u8 bytes[8];memset(bytes,0x37,sizeof bytes);
  if(!strcmp(argv[3],"fallback-fail")){no_thread=1;fail_mode=1;tcq_store(&disk,99,bytes,sizeof bytes);}
  else if(!strcmp(argv[3],"fail")){fail_mode=1;tcq_store(&disk,99,bytes,sizeof bytes);}
  else if(!strcmp(argv[3],"fallback")){no_thread=1;tcq_store(&disk,102,bytes,sizeof bytes);}
  else {tcq_store(&disk,100,bytes,sizeof bytes);memset(bytes,0x84,sizeof bytes);tcq_store(&disk,101,bytes,sizeof bytes);}
  assert(tcq_close(&disk,1500000000ull));assert(disk.n==0&&disk.bytes==0);
  if(!strcmp(argv[3],"fail")){assert(disk.failures==1);}
  if(!strcmp(argv[3],"fallback-fail")){assert(disk.failures==1 && disk.sync_fallback==1 && !disk.sync_active);}
  if(!strcmp(argv[3],"fallback")){assert(disk.sync_fallback==1&&!disk.sync_active);}
  return 0;
 }
 assert(!strcmp(argv[2],"queue"));TcQ q={0};assert(tcq_close(&q,1000000));assert(!tcq_copy(&q,1,4));tcq_init(&q,slow_write);__atomic_store_n(&gate,1,__ATOMIC_RELEASE);
u8 a[17];memset(a,0xa5,sizeof a);assert(tcq_offer(&q,1,a,4));while(!__atomic_load_n(&entered,__ATOMIC_ACQUIRE))pause_ms();a[0]=0xff;u8* rd=tcq_copy(&q,1,4);assert(rd&&rd[0]==0xa5);rd[0]=0x14;free(rd);assert(!tcq_copy(&q,1,3));a[0]=0xa5;assert(tcq_offer(&q,1,a,4)&&q.dupes==1);assert(tcq_offer(&q,2,a,8));assert(!tcq_offer(&q,4,a,5));tcq_sync_done(&q,1);
assert(tcq_offer(&q,3,a,4));assert(!tcq_offer(&q,4,a,1));tcq_sync_done(&q,1);assert(!tcq_offer(&q,4,a,17));tcq_sync_done(&q,1);assert(q.peak==16&&q.peak_n==3&&q.sync_fallback==3);assert(!tcq_close(&q,10000000));assert(tcq_offer(&q,4,a,1)&&q.discard_after_close==1);a[0]=0;__atomic_store_n(&gate,0,__ATOMIC_RELEASE);
assert(tcq_close(&q,1500000000ull)&&tcq_close(&q,1500000000ull));assert(q.failures==1&&q.done_jobs==3&&q.n==0&&q.bytes==0);assert(oc==3&&order[0]==1&&order[1]==2&&order[2]==3&&payload[1]==0xa5&&payload[2]==0xa5);assert(!tcq_copy(&q,1,4));
TcQ n={0};tcq_init(&n,slow_write);no_thread=1;assert(!tcq_offer(&n,1,a,4));assert(!tcq_close(&n,10000000));tcq_sync_done(&n,1);assert(tcq_close(&n,100000000)&&n.sync_fallback==1&&!n.n);no_thread=0;
TcQ z={0};tcq_init(&z,slow_write);fail_alloc=1;assert(!tcq_offer(&z,1,a,5));tcq_sync_done(&z,1);fail_alloc=0;assert(tcq_close(&z,1000000000)&&z.peak==0);
puts("ownership, pending read/dup and size; FIFO, byte+slot caps; thread/alloc/write failures, sync drain, timeout and idempotent close: passed");return 0;}
