/* Synthetic files only. Run in a new empty working directory. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
static int opens;
static FILE* counted_fopen(const char* path,const char* mode){ ++opens; return fopen(path,mode); }
#define fopen counted_fopen
#include "warm_cache_probe.h"
#undef fopen

static void put(const char* path,const char* bytes){
  FILE* f=fopen(path,"wb"); assert(f); size_t n=strlen(bytes);
  assert(fwrite(bytes,1,n,f)==n); assert(!fclose(f));
}
int main(void){
  put("normal.bin","12345678payload");
  int old=opens;
  assert(swr_warm_bin_present("normal.bin"));
#ifdef _WIN32
  assert(opens==old); /* Did not open the file for data. */
#else
  assert(opens==old+1);
#endif
  assert(!swr_warm_bin_present("absent.bin"));
  assert(!swr_warm_bin_present("absent-dir/missing.bin"));
  put("short.bin","f"); put("empty.bin","");
  old=opens; assert(swr_warm_bin_present("short.bin") && swr_warm_bin_present("empty.bin")); assert(opens==old+2);
  /* Short/corrupt files were not prevalidated by the old presence-only open either. */
  FILE* f=fopen("normal.bin","rb"); assert(f); char got[24]={0}; assert(fread(got,1,sizeof got,f)==15); fclose(f);
  assert(!strcmp(got,"12345678payload"));
#ifdef _WIN32
  assert(CreateDirectoryA("dir.bin",NULL)); old=opens; assert(!swr_warm_bin_present("dir.bin")); assert(opens==old+1);
  /* A hint doesn't grant read access or reserve the file against later changes. */
  HANDLE h=CreateFileA("normal.bin",GENERIC_READ,0,NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
  assert(h!=INVALID_HANDLE_VALUE); assert(swr_warm_bin_present("normal.bin")); assert(fopen("normal.bin","rb")==NULL); CloseHandle(h);
#endif
  assert(!remove("normal.bin")); assert(!swr_warm_bin_present("normal.bin")); puts("warm-cache probes: ok"); return 0;
}
