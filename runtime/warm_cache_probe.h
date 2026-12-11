/* SwitchRecomp - Copyright 2026 MZ Labs. AGPL-3.0; see LICENSE.txt and NOTICE.txt. */
#ifndef SWR_WARM_CACHE_PROBE_H
#define SWR_WARM_CACHE_PROBE_H
#include <stdio.h>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

/* Only a hint when queuing OPTIONAL startup work. Never use this to accept a binary:
   the live shader loader must reopen the file, read it, and check the GL link result.
   A typical visited Windows pack references hundreds of bins. Opening all of them for
   data here, without reading any, can postpone the very first frame by seconds. */
static inline int swr_warm_bin_present(const char* path){
#ifdef _WIN32
  WIN32_FILE_ATTRIBUTE_DATA a;
  if(GetFileAttributesExA(path, GetFileExInfoStandard, &a)){
    DWORD special=FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_DEVICE|FILE_ATTRIBUTE_REPARSE_POINT|
                  FILE_ATTRIBUTE_OFFLINE|FILE_ATTRIBUTE_ENCRYPTED;
    /* A local-looking entry large enough for the two-u32 header and its payload. */
    if(!(a.dwFileAttributes&special) && !a.nFileSizeHigh && a.nFileSizeLow>8 &&
       a.nFileSizeLow<8u+(64u<<20)) return 1;
  }else{
    DWORD e=GetLastError();
    if(e==ERROR_FILE_NOT_FOUND || e==ERROR_PATH_NOT_FOUND) return 0;
  }
#endif
  /* Preserve the previous probe on other platforms and on ambiguous paths. */
  FILE* f=fopen(path,"rb");
  if(!f) return 0;
  fclose(f); return 1;
}
#endif
