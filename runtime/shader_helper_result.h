/* SwitchRecomp - Copyright 2026 MZ Labs
   Licensed under the GNU Affero General Public License v3.0, see LICENSE.txt and NOTICE.txt.
   Forks and derived works have to keep the credit to SwitchRecomp by MZ Labs and the startup screen. */
#ifndef SWR_SHADER_HELPER_RESULTS_H
#define SWR_SHADER_HELPER_RESULTS_H
/* A nonzero exit alone cannot distinguish the compiler, application teardown and IPC faults.
   Only the private helper's own unhandled-exception handler emits this reserved status. */
#define SHP_EXCEPTION_EXIT 0xC0DEu
enum { SHP_COMPILED=1, SHP_REJECTED=0, SHP_EXCEPTION=-1, SHP_UNAVAILABLE=-2,
       SHP_ADAPTER_MISMATCH=-3, SHP_DEADLINE=-4, SHP_TRANSPORT=-5,
       SHP_UNEXPECTED_EXIT=-6, SHP_NO_MEMORY=-7 };
enum { SHP_READ_BROKEN=0, SHP_READ_OK=1, SHP_READ_TIMEOUT=2 };
static inline int shp_failure_result(int read_status, int exited, unsigned long code){
  if(exited) return code==SHP_EXCEPTION_EXIT? SHP_EXCEPTION : SHP_UNEXPECTED_EXIT;
  return read_status==SHP_READ_TIMEOUT? SHP_DEADLINE : SHP_TRANSPORT;
}
static inline int shp_permanent_fault(int result,int exceptions){ return result==SHP_EXCEPTION && exceptions==3; }
/* The live shader object already remembers failure; background warm-up and an independently
   requested draw may have separate jobs for the same key. Defer those duplicates for this
   process, not the next launch. Limit memory and probing under systemic I/O failures. */
#define SHP_DEFERRED_CAP 256
typedef struct { unsigned long long keys[SHP_DEFERRED_CAP]; } ShpDeferred;
static inline int shp_deferred(ShpDeferred* d, unsigned long long key, int remember){
  if(!key) return 0;
  unsigned index=(unsigned)(key^(key>>32))&(SHP_DEFERRED_CAP-1);
  for(unsigned n=0;n<SHP_DEFERRED_CAP;n++,index=(index+1)&(SHP_DEFERRED_CAP-1)){
    unsigned long long k=__atomic_load_n(&d->keys[index],__ATOMIC_ACQUIRE);
    if(k==key) return 1;
    if(!k){
      if(!remember) return 0;
      if(__atomic_compare_exchange_n(&d->keys[index],&k,key,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE) || k==key) return 1;
    }
  }
  return 0; /* still skip the failed job; don't globally disable the helper */
}
static inline const char* shp_transient_reason(int r){
  switch(r){
    case SHP_DEADLINE: return "the shader helper exceeded its deadline";
    case SHP_TRANSPORT: return "the shader helper's pipe or response failed";
    case SHP_UNEXPECTED_EXIT: return "the shader helper exited unexpectedly";
    case SHP_NO_MEMORY: return "not enough memory to receive the shader helper's result";
    default: return 0;
  }
}
#endif
