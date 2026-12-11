/* SwitchRecomp - Copyright 2026 MZ Labs
   Licensed under the GNU Affero General Public License v3.0, see LICENSE.txt and NOTICE.txt. */
#define _XOPEN_SOURCE 600
#include "wsl_gpu_guard.h"
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
int main(void){
 const char *ms="Microsoft Corporation",*rtx="D3D12 (NVIDIA GeForce RTX 3060)";
 assert(!wsg_wsl_kernel(NULL) && !wsg_wsl_kernel("6.8.0-generic") && !wsg_wsl_kernel("6.1-microsoft-azure"));
 assert(wsg_wsl_kernel("6.6.87.2-microsoft-standard-WSL2") && wsg_wsl_kernel("4.19.128-microsoft-standard") && wsg_wsl_kernel("6.6-custom-WSL2"));
 assert(wsg_classify(NULL,NULL,NULL,NULL,0,0)==WSG_OFF);
 assert(wsg_classify("0",NULL,"llvmpipe",NULL,1,0)==WSG_OFF);
 assert(wsg_classify("",NULL,NULL,NULL,0,0)==WSG_OFF);
 assert(wsg_classify("yes",ms,rtx,NULL,1,1)==WSG_BAD_OPT);
 assert(wsg_classify("1",ms,rtx,NULL,1,1)==WSG_HARDWARE);
 assert(wsg_classify("1",ms,rtx,"FoRcE rTx",1,1)==WSG_HARDWARE);
 assert(wsg_classify("1",ms,rtx,"D3D12",1,1)==WSG_MISMATCH);
 assert(wsg_classify("1",ms,rtx,"Radeon",1,1)==WSG_MISMATCH);
 assert(wsg_classify("1",ms,rtx,NULL,1,0)==WSG_UNKNOWN);
 assert(wsg_classify("1",ms,rtx,NULL,0,1)==WSG_OTHER_BACKEND);
 assert(wsg_classify("1","not Mesa D3D12",rtx,NULL,1,1)==WSG_UNKNOWN);
 assert(wsg_classify("1",ms,"D3D12 (FUTURE ADAPTER)",NULL,1,1)==WSG_UNKNOWN);
 assert(wsg_classify("1",ms,"D3D12 (Intel(R) Graphics)",NULL,1,1)==WSG_HARDWARE);
 assert(wsg_classify("1",ms,"D3D12 (AMD Radeon RX Test)",NULL,1,1)==WSG_HARDWARE);
 assert(wsg_classify("1",ms,"D3D12 (NVIDIA GeForce RTX",NULL,1,1)==WSG_UNKNOWN);
 assert(wsg_classify("1",ms,"D3D12 (Microsoft Basic Render Driver)",NULL,1,1)==WSG_SOFTWARE);
 assert(wsg_classify("1","Mesa","llvmpipe (LLVM 23.1.6, 256 bits)",NULL,1,0)==WSG_SOFTWARE);
 assert(wsg_classify("1","Mesa","softpipe",NULL,1,0)==WSG_SOFTWARE);
 assert(wsg_classify("1",ms,"D3D12 (Microsoft WARP Adapter)",NULL,1,1)==WSG_SOFTWARE);
 assert(wsg_classify("1",NULL,NULL,NULL,1,0)==WSG_UNKNOWN);
 assert(wsg_classify("1","Mesa","zink Vulkan/D3D12 RTX 3060",NULL,1,1)==WSG_UNKNOWN);
 char tmp[]="/tmp/oj-wsg-fixture-XXXXXX";int t=mkstemp(tmp);assert(t>=0);assert(!wsg_open_character_device(tmp));close(t);unlink(tmp);
 int m=posix_openpt(O_RDWR|O_NOCTTY);assert(m>=0 && !grantpt(m) && !unlockpt(m));
 char *p=ptsname(m);assert(p && !wsg_open_character_device(p));int f=open(p,O_RDONLY|O_NOCTTY);
 assert(f>=0 && wsg_open_character_device(p));close(f);assert(!wsg_open_character_device(p));close(m);
 assert(strstr(wsg_reason(WSG_OTHER_BACKEND),"alternate game renderer"));
 assert(strstr(wsg_reason(WSG_SOFTWARE),"software") && strstr(wsg_reason(WSG_UNKNOWN),"not verified"));
 puts("WSL GL classification and descriptor evidence controls passed");
}