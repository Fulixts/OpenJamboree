/* SwitchRecomp - Copyright 2026 MZ Labs
   Licensed under the GNU Affero General Public License v3.0, see LICENSE.txt and NOTICE.txt. */
#ifndef SWR_WSL_HARDWARE_GUARD_H
#define SWR_WSL_HARDWARE_GUARD_H
/* Explicit diagnostic for Linux/WSLg Mesa D3D12 only. No adapter enumeration,
   no driver selection, no global change. Inspect the actual GL strings and an
   already-open DXG character device, never just DISPLAY or a PCI inventory. */
#include <dirent.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/utsname.h>
enum wsg { WSG_OFF, WSG_HARDWARE, WSG_SOFTWARE, WSG_UNKNOWN, WSG_OTHER_BACKEND, WSG_MISMATCH, WSG_BAD_OPT };
static int wsg_contains(const char *s,size_t n,const char *t){
  size_t m=strlen(t); if(!m || m>n) return 0;
  for(size_t i=0;i<=n-m;i++) if(!strncasecmp(s+i,t,m)) return 1;
  return 0;
}
/* Only graphical Linux builds compiled this code. Do not impose the WSL contract on
   native Linux; a positive "hardware verified" message is possible only after the GL/DXG checks. */
static int wsg_wsl_kernel(const char *release){
  if(!release)return 0;
  size_t n=strlen(release);
  return wsg_contains(release,n,"microsoft-standard") || wsg_contains(release,n,"wsl2");
}
static int wsg_open_character_device(const char *name){
  struct stat target,st; if(stat(name,&target) || !S_ISCHR(target.st_mode)) return 0;
  DIR *dir=opendir("/proc/self/fd"); if(!dir) return 0;
  int found=0; struct dirent *e;
  while((e=readdir(dir))!=NULL){ char *end; long n=strtol(e->d_name,&end,10);
    if(*e->d_name<'0'||*e->d_name>'9'||*end||n<0||n>INT_MAX)continue;
    if(!fstat((int)n,&st) && S_ISCHR(st.st_mode) && st.st_rdev==target.st_rdev){found=1;break;}
  }
  closedir(dir);return found;
}
static enum wsg wsg_classify(const char *flag,const char *vendor,const char *renderer,
                              const char *want,int gl_game,int dxg){
  if(!flag||!*flag||!strcmp(flag,"0"))return WSG_OFF;
  if(strcmp(flag,"1"))return WSG_BAD_OPT;
  if(!gl_game)return WSG_OTHER_BACKEND;
  if(!renderer || !*renderer)return WSG_UNKNOWN;
  const char *sw[]={"llvmpipe","softpipe","swrast","lavapipe","swiftshader","gdi generic",
    "software rasterizer","software adapter","basic render driver","basic display adapter","microsoft warp","d3d12 (warp"};
  size_t n=strlen(renderer);
  for(unsigned i=0;i<sizeof sw/sizeof sw[0];i++)if(wsg_contains(renderer,n,sw[i]))return WSG_SOFTWARE;
  if(!vendor||strcasecmp(vendor,"Microsoft Corporation")||!dxg||n<10||strncasecmp(renderer,"D3D12 (",7)||renderer[n-1]!=')')
    return WSG_UNKNOWN;
  const char *a=renderer+7;size_t al=n-8;
  /* Conservative positive list: future unfamiliar IDs are "not verified", not "software". */
  const char *hw[]={"NVIDIA ","AMD ","Radeon ","Intel ","Intel(R) "};int known=0;
  for(unsigned i=0;i<sizeof hw/sizeof hw[0];i++){size_t k=strlen(hw[i]);if(al>k&&!strncasecmp(a,hw[i],k)){known=1;break;}}
  if(!known)return WSG_UNKNOWN;
  if(want&&*want&&!wsg_contains(a,al,want))return WSG_MISMATCH;
  return WSG_HARDWARE;
}
static const char *wsg_reason(enum wsg c){
  switch(c){
    case WSG_HARDWARE:return "hardware verified: this OpenGL context selected a recognized D3D12 adapter and this process has the WSL GPU bridge open.";
    case WSG_SOFTWARE:return "software renderer selected; the WSL hardware requirement was not met.";
    case WSG_MISMATCH:return "an active hardware adapter was found, but it does not match MESA_D3D12_DEFAULT_ADAPTER_NAME.";
    case WSG_BAD_OPT:return "SWR_WSL_REQUIRE_GPU must be 1 (required), 0 (off), or unset.";
    case WSG_OTHER_BACKEND:return "not verified: an alternate game renderer was requested; its OpenGL presentation context does not identify the device used for game rendering.";
    case WSG_UNKNOWN:return "not verified: a Mesa D3D12 hardware OpenGL context with an open /dev/dxg could not be confirmed.";
    default:return "disabled";
  }
}
#endif