/* SwitchRecomp - Copyright 2026 MZ Labs
   Licensed under the GNU Affero General Public License v3.0, see LICENSE.txt and NOTICE.txt.
   Forks and derived works have to keep the credit to SwitchRecomp by MZ Labs and the startup screen. */
#ifndef SWR_RENDER_SCALE_H
#define SWR_RENDER_SCALE_H
/* one row/column targets hold data (lighting, exposure), not images. scaling them changes how many entries there
   are and what they cover, even if the size rounds back to native */
static inline float swr_rt_scale(unsigned w, unsigned h, float scene_scale){
  return (w==1 || h==1)? 1.0f : scene_scale;
}
static inline unsigned swr_scaled_dim(unsigned v, float scale){
  unsigned n=(unsigned)(v*scale+0.5f); return n? n : 1;
}
/* Low worker occupancy is not spare GPU capacity if the game is barely presenting frames.
   Use the existing 28.5 fps policy (bug 60), including 30 fps modes. */
static inline int swr_res_can_raise(double fps, double swap_wait, double worker_busy){
  return fps >= 28.5 && swap_wait < 0.04 && worker_busy < 0.65;
}

/* glCopyImageSubData takes origins and extents, not allocation dimensions.
   Round both edges separately; zero is a legal origin and a subpixel interval may be empty. */
static inline unsigned swr_scaled_copy_axis(unsigned s, unsigned sl, unsigned d, unsigned dl,
                                           unsigned n, float scale, unsigned* so, unsigned* ds){
  if(s>=sl || d>=dl || !n) return 0;
  if(n>sl-s) n=sl-s;
  if(n>dl-d) n=dl-d;
  *so=(unsigned)(s*scale+0.5f); *ds=(unsigned)(d*scale+0.5f);
  unsigned se=(s+n==sl)? swr_scaled_dim(sl,scale) : (unsigned)((s+n)*scale+0.5f);
  unsigned de=(d+n==dl)? swr_scaled_dim(dl,scale) : (unsigned)((d+n)*scale+0.5f);
  if(se<=*so || de<=*ds) return 0;
  return (se-*so<de-*ds)? se-*so : de-*ds;
}
#endif
