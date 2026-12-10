/* SwitchRecomp - Copyright 2026 MZ Labs
   Licensed under the GNU Affero General Public License v3.0, see LICENSE.txt and NOTICE.txt.
   Forks and derived works have to keep the credit to SwitchRecomp by MZ Labs and the startup screen. */
#ifndef SWR_COMPUTE_READBACK_H
#define SWR_COMPUTE_READBACK_H
#include <string.h>

/* Copy + fence + coherent mapping already backs the non-NVIDIA path. Native Windows measurements
   justify extending its default only to the tested desktop model; leave other NVIDIA devices,
   laptop/Ti variants and Wine alone. The caller still falls back if the actual map fails. */
static inline int swr_compute_persistent(const char* override, int native_windows,
                                         const char* vendor, const char* renderer,
                                         int major, int minor, int entrypoints){
  static const char card[]="NVIDIA GeForce RTX 3060";
  if(!entrypoints) return 0;
  if(override) return !strcmp(override,"persistent"); /* keep the existing =call opt-out */
  if(!vendor || !strstr(vendor,"NVIDIA")) return 1; /* unchanged, including Mesa D3D12 */
  if(!native_windows || strcmp(vendor,"NVIDIA Corporation") || !renderer ||
     major<4 || (major==4 && minor<4)) return 0; /* coherent storage is core in 4.4 */
  return !strncmp(renderer,card,sizeof card-1) &&
         (renderer[sizeof card-1]=='/' || renderer[sizeof card-1]=='\0');
}
#endif
