/* SwitchRecomp - Copyright 2026 MZ Labs
   Licensed under the GNU Affero General Public License v3.0, see LICENSE.txt and NOTICE.txt.
   Forks and derived works have to keep the credit to SwitchRecomp by MZ Labs and the startup screen. */
#ifndef SWR_TEXTURE_CACHE_WRITER_H
#define SWR_TEXTURE_CACHE_WRITER_H
/* Opt-in write-behind for optional BC3 files only. Include after runtime/rt.h.
   It never owns GL objects, guest memory or the caller's upload buffer. */
#include <errno.h>
#include <fcntl.h>
#if defined(_WIN32)
#include <io.h>
#include <process.h>
#include <sys/stat.h>
#define TCQ_GETPID _getpid
#define TCQ_OPEN_TEMP(p) _open((p),_O_WRONLY|_O_CREAT|_O_EXCL|_O_BINARY|_O_NOINHERIT,_S_IREAD|_S_IWRITE)
#ifndef TCQ_WRITE_FD
#define TCQ_WRITE_FD _write
#endif
#ifndef TCQ_CLOSE_FD
#define TCQ_CLOSE_FD _close
#endif
#else
#include <unistd.h>
#define TCQ_GETPID getpid
#define TCQ_OPEN_TEMP(p) open((p),O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0666)
#ifndef TCQ_WRITE_FD
#define TCQ_WRITE_FD write
#endif
#ifndef TCQ_CLOSE_FD
#define TCQ_CLOSE_FD close
#endif
#endif
/* A process/sequence-specific temporary prevents independent writers from
   sharing the pending name. Readers only ever open the final .bc3 file. */
static int tcq_publish(const char* final,const u8* data,size_t bytes){
 if(!final||!data||!bytes)return 0;
 char tmp[1500];static unsigned sequence;
 unsigned serial=__atomic_add_fetch(&sequence,1,__ATOMIC_RELAXED);
 int len=snprintf(tmp,sizeof tmp,"%s.%lu.%llu.%u.tmp",final,(unsigned long)TCQ_GETPID(),
                  (unsigned long long)plat_ns(),serial);
 if(len<0||(size_t)len>=sizeof tmp)return 0;
 /* A stalled optional write must not hold a FILE lock: shutdown still uses the
    normal process-wide stdio flush for logs, saves and other ordinary streams. */
 int fd=TCQ_OPEN_TEMP(tmp);if(fd<0)return 0;
 size_t wrote=0;
 while(wrote<bytes){
  size_t left=bytes-wrote;unsigned chunk=left>(1u<<30)?(1u<<30):(unsigned)left;
  i64 n;do{n=TCQ_WRITE_FD(fd,data+wrote,chunk);}while(n<0&&errno==EINTR);
  if(n!=(i64)chunk)break; /* optional cache: never publish a short or failed write */
  wrote+=chunk;
 }
 int closed=TCQ_CLOSE_FD(fd);
 if(wrote==bytes&&!closed&&!rename(tmp,final))return 1;
 remove(tmp);return 0;
}
#undef TCQ_GETPID
#undef TCQ_OPEN_TEMP
#undef TCQ_WRITE_FD
#undef TCQ_CLOSE_FD
/* Single FIFO, includes the entry being written in both caps; copies callers' bytes.
   PMutex/PCond and plat_* come from this runtime; queued data belongs to the queue. */
#ifndef TCQ_SLOTS
#define TCQ_SLOTS 256u
#endif
#ifndef TCQ_BUDGET
#define TCQ_BUDGET ((size_t)32u<<20)
#endif
#ifndef TCQ_ALLOC
#define TCQ_ALLOC malloc
#endif
_Static_assert(TCQ_SLOTS > 0 && TCQ_BUDGET > 0, "cache queue bounds must be positive");
typedef struct {u64 key;size_t n;u8* p;} TcQJob;
typedef int (*TcQWrite)(u64,const u8*,size_t);
typedef struct {
 PMutex lock;PCond cv;int ready,closed,started,done;unsigned front,n,published,sync_active;
 size_t bytes,peak;unsigned peak_n;TcQJob jobs[TCQ_SLOTS];TcQWrite write;
 u64 enq,done_jobs,failures,dupes,ram_reads,sync_fallback,discard_after_close;
} TcQ;
static void tcq_worker(void* arg){
 TcQ* q=(TcQ*)arg;plat_thread_low_priority();pm_lock(&q->lock);
 for(;;){
  while(!q->n&&!q->closed)pc_wait(&q->cv,&q->lock,1000000000ll);
  if(!q->n&&q->closed){q->done=1;pc_broadcast(&q->cv);pm_unlock(&q->lock);return;}
  TcQJob j=q->jobs[q->front];pm_unlock(&q->lock);
  int ok=q->write(j.key,j.p,j.n);
  pm_lock(&q->lock);free(j.p);q->jobs[q->front].p=NULL;q->front=(q->front+1u)%TCQ_SLOTS;
  q->n--;q->bytes-=j.n;q->done_jobs++;q->failures+=!ok;__atomic_store_n(&q->published,q->n,__ATOMIC_RELEASE);
 }
}
static void tcq_init(TcQ* q,TcQWrite write){pm_init(&q->lock);pc_init(&q->cv);q->write=write;__atomic_store_n(&q->ready,1,__ATOMIC_RELEASE);}
/* Nonzero only if this optional write was accepted/already queued, or shutdown
   already stopped accepting new work. Caller immediately falls back to the old
   synchronous path on capacity, allocation or thread-creation failure. */
/* Private to tcq_store: valid arguments and initialized queue required. */
static int tcq_offer(TcQ* q,u64 key,const u8* b,size_t n){
 if(!key||!b||!n||!__atomic_load_n(&q->ready,__ATOMIC_ACQUIRE))return 0;
 pm_lock(&q->lock);
 if(q->closed){q->discard_after_close++;pm_unlock(&q->lock);return 1;}
 if(n>TCQ_BUDGET)goto fallback;
 for(unsigned j=0;j<q->n;j++){TcQJob* v=&q->jobs[(q->front+j)%TCQ_SLOTS];
  if(v->key==key&&v->n==n&&!memcmp(v->p,b,n)){q->dupes++;pm_unlock(&q->lock);return 1;}}
 if(q->n==TCQ_SLOTS||q->bytes>TCQ_BUDGET-n||q->started<0)goto fallback;
 if(!q->started){if(plat_thread(tcq_worker,q,256u<<10)){q->started=-1;goto fallback;}q->started=1;}
 u8* p=(u8*)TCQ_ALLOC(n);if(!p)goto fallback;memcpy(p,b,n);
 q->jobs[(q->front+q->n)%TCQ_SLOTS]=(TcQJob){key,n,p};q->n++;q->bytes+=n;q->enq++;
 if(q->bytes>q->peak)q->peak=q->bytes;if(q->n>q->peak_n)q->peak_n=q->n;
 __atomic_store_n(&q->published,q->n,__ATOMIC_RELEASE);pc_signal(&q->cv);pm_unlock(&q->lock);return 1;
fallback:q->sync_fallback++;q->sync_active++;pm_unlock(&q->lock);return 0;
}
static void tcq_sync_done(TcQ* q,int ok){pm_lock(&q->lock);q->failures+=!ok;q->sync_active--;pc_broadcast(&q->cv);pm_unlock(&q->lock);}
/* Keep the synchronous fallback inside the same shutdown barrier as queued writes. */
static void tcq_store(TcQ* q,u64 key,const u8* src,size_t n){
 if(!key||!src||!n||!__atomic_load_n(&q->ready,__ATOMIC_ACQUIRE))return;
 if(!tcq_offer(q,key,src,n))tcq_sync_done(q,q->write(key,src,n));
}
static u8* tcq_copy(TcQ* q,u64 key,size_t n){
 if(!key||!n||n>TCQ_BUDGET||n>SIZE_MAX-16||!__atomic_load_n(&q->published,__ATOMIC_ACQUIRE))return NULL;
 pm_lock(&q->lock);u8* out=NULL;for(unsigned j=0;j<q->n;j++){TcQJob* v=&q->jobs[(q->front+q->n-1u-j)%TCQ_SLOTS];
  if(v->key==key&&v->n==n){out=(u8*)TCQ_ALLOC(n+16);if(out){memcpy(out,v->p,n);q->ram_reads++;}break;}}
 pm_unlock(&q->lock);return out;
}
static int tcq_close(TcQ* q,u64 budget){
 if(!__atomic_load_n(&q->ready,__ATOMIC_ACQUIRE))return 1;
 u64 t0=plat_ns();pm_lock(&q->lock);q->closed=1;pc_broadcast(&q->cv);
 while((q->started>0&&!q->done)||q->sync_active){u64 elapsed=plat_ns()-t0;if(elapsed>=budget){pm_unlock(&q->lock);return 0;}
   pc_wait(&q->cv,&q->lock,(i64)(budget-elapsed));}
 pm_unlock(&q->lock);return 1;
}
#endif
