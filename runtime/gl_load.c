/* SwitchRecomp - Copyright 2026 MZ Labs
   Licensed under the GNU Affero General Public License v3.0, see LICENSE.txt and NOTICE.txt.
   Forks and derived works have to keep the credit to SwitchRecomp by MZ Labs and the startup screen. */
/* GL function pointer loading */
#define SWR_GL_NOMACROS
#include "glfn.h"
#include <stddef.h>
#define X(T,n) T p_##n;
SWR_GL_FUNCS(X)
#undef X
PFNGLCLIPCONTROLPROC_ p_glClipControl;
PFNGLPROGRAMBINARYPROC p_glProgramBinary; PFNGLGETPROGRAMBINARYPROC p_glGetProgramBinary; PFNGLPROGRAMPARAMETERIPROC p_glProgramParameteri;
int swr_gl_load(void* (*gp)(const char*)){
  int ok=1;
#if defined(_WIN32)
  HMODULE gl=LoadLibraryA("opengl32.dll");
#define GETP(n) (gp(n)? gp(n) : (void*)GetProcAddress(gl,n))
#else
#define GETP(n) gp(n)
#endif
#define X(T,n) p_##n=(T)GETP(#n); if(!p_##n) ok=0;
  SWR_GL_FUNCS(X)
#undef X
  p_glClipControl=(PFNGLCLIPCONTROLPROC_)GETP("glClipControl");
  p_glProgramBinary=(PFNGLPROGRAMBINARYPROC)GETP("glProgramBinary"); p_glGetProgramBinary=(PFNGLGETPROGRAMBINARYPROC)GETP("glGetProgramBinary"); p_glProgramParameteri=(PFNGLPROGRAMPARAMETERIPROC)GETP("glProgramParameteri");
  return ok;
}

#if !defined(_WIN32)
/* Mesa through EGL, for hosts whose own GL stops below 4.3 (macOS: 4.1). The context renders into an offscreen
   pbuffer (its framebuffer 0 is what gpu_gl.c presents to) and swr_egl_readback hands the pixels to the backend,
   which shows them with its own 2D path. libEGL is dlopen'd, so builds need no EGL headers or libraries */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef void* EGLDisplay_; typedef void* EGLConfig_; typedef void* EGLContext_; typedef void* EGLSurface_; typedef int EGLint_;
static struct {
  void* (*GetProcAddress)(const char*); EGLDisplay_ (*GetPlatformDisplay)(unsigned,void*,const EGLint_*); EGLDisplay_ (*GetDisplay)(void*);
  unsigned (*Initialize)(EGLDisplay_,EGLint_*,EGLint_*); unsigned (*Terminate)(EGLDisplay_); unsigned (*BindAPI)(unsigned);
  unsigned (*ChooseConfig)(EGLDisplay_,const EGLint_*,EGLConfig_*,EGLint_,EGLint_*); EGLContext_ (*CreateContext)(EGLDisplay_,EGLConfig_,EGLContext_,const EGLint_*);
  unsigned (*DestroyContext)(EGLDisplay_,EGLContext_); EGLSurface_ (*CreatePbufferSurface)(EGLDisplay_,EGLConfig_,const EGLint_*);
  unsigned (*MakeCurrent)(EGLDisplay_,EGLSurface_,EGLSurface_,EGLContext_); EGLint_ (*GetError)(void); const char* (*QueryString)(EGLDisplay_,EGLint_);
} egl;
static void* g_egl_lib; static EGLDisplay_ g_edpy; static EGLContext_ g_ectx, g_ewctx[4]; static EGLSurface_ g_esurf; static int g_enw;

static int egl_load(void){
  if(g_egl_lib) return 1;
  char p[1100]; const char* d=getenv("SWR_MESA_DIR"); const char* tries[8]; int n=0; static char pd[2][1100];
  if(d){ snprintf(pd[0],sizeof pd[0],"%s/lib/libEGL.1.dylib",d); snprintf(pd[1],sizeof pd[1],"%s/lib/libEGL.so.1",d); tries[n++]=pd[0]; tries[n++]=pd[1]; }
#if defined(__APPLE__)
  tries[n++]="/opt/homebrew/opt/mesa/lib/libEGL.1.dylib"; tries[n++]="/usr/local/opt/mesa/lib/libEGL.1.dylib"; tries[n++]="libEGL.1.dylib";
#else
  tries[n++]="libEGL.so.1";
#endif
  for(int i=0;i<n && !g_egl_lib;i++) g_egl_lib=dlopen(tries[i],RTLD_NOW|RTLD_LOCAL);
  if(!g_egl_lib){ fprintf(stderr,"gl provider: Mesa's libEGL not found (macOS: brew install mesa, or SWR_MESA_DIR=<mesa prefix>)\n"); return 0; }
  (void)p;
  void** f[]={(void**)&egl.GetProcAddress,(void**)&egl.GetDisplay,(void**)&egl.Initialize,(void**)&egl.Terminate,(void**)&egl.BindAPI,(void**)&egl.ChooseConfig,
              (void**)&egl.CreateContext,(void**)&egl.DestroyContext,(void**)&egl.CreatePbufferSurface,(void**)&egl.MakeCurrent,(void**)&egl.GetError,(void**)&egl.QueryString};
  const char* nm[]={"eglGetProcAddress","eglGetDisplay","eglInitialize","eglTerminate","eglBindAPI","eglChooseConfig","eglCreateContext","eglDestroyContext",
                    "eglCreatePbufferSurface","eglMakeCurrent","eglGetError","eglQueryString"};
  for(int i=0;i<12;i++) if(!(*f[i]=dlsym(g_egl_lib,nm[i]))){ fprintf(stderr,"gl provider: libEGL lacks %s\n",nm[i]); dlclose(g_egl_lib); g_egl_lib=NULL; return 0; }
  egl.GetPlatformDisplay=(EGLDisplay_(*)(unsigned,void*,const EGLint_*))egl.GetProcAddress("eglGetPlatformDisplayEXT");
  return 1; }

void* swr_egl_proc(const char* name){ return egl.GetProcAddress? egl.GetProcAddress(name) : NULL; }

void swr_egl_destroy(void){
  if(!g_edpy) return;
  egl.MakeCurrent(g_edpy,NULL,NULL,NULL); egl.Terminate(g_edpy);   /* frees the contexts and the pbuffer */
  g_edpy=NULL; g_ectx=NULL; g_esurf=NULL; memset(g_ewctx,0,sizeof g_ewctx); g_enw=0; }

/* driver: "zink" (Vulkan underneath: KosmicKrisp or MoltenVK on macOS) or "llvmpipe" (CPU). w x h: the offscreen
   framebuffer; nworkers shared contexts for the shader compile threads. 1 = a GL >= 4.3 core context is current here */
int swr_egl_create(const char* driver, int w, int h, int nworkers){
  if(!egl_load()) return 0;
  swr_egl_destroy();
  /* Mesa reads these when the display is initialised */
  if(!strcmp(driver,"llvmpipe")){ setenv("LIBGL_ALWAYS_SOFTWARE","1",1); setenv("GALLIUM_DRIVER","llvmpipe",1); unsetenv("MESA_LOADER_DRIVER_OVERRIDE"); }
  else { unsetenv("LIBGL_ALWAYS_SOFTWARE"); setenv("GALLIUM_DRIVER",driver,1); setenv("MESA_LOADER_DRIVER_OVERRIDE",driver,1); }
  if(!strcmp(driver,"zink")){
#if defined(__APPLE__)
    /* zink needs Mesa's own Vulkan-on-Metal driver (KosmicKrisp, macOS 26+): MoltenVK lacks robustness2 nullDescriptor */
    if(!getenv("VK_DRIVER_FILES") && !getenv("VK_ICD_FILENAMES")){ const char* d=getenv("SWR_MESA_DIR"); char icd[1100];
      const char* pre[]={d? d : "", "/opt/homebrew", "/usr/local"};
      for(int i= d? 0 : 1;i<3;i++){ snprintf(icd,sizeof icd,"%s/share/vulkan/icd.d/kosmickrisp_mesa_icd.aarch64.json",pre[i]);
        FILE* f=fopen(icd,"rb"); if(f){ fclose(f); setenv("VK_DRIVER_FILES",icd,1); break; } } }
#endif
    /* KosmicKrisp has no custom border colours and zink then caps itself at GL 2.1; compute and SSBOs still work */
    setenv("MESA_GL_VERSION_OVERRIDE","4.6",0); setenv("MESA_GLSL_VERSION_OVERRIDE","460",0); }
  g_edpy= egl.GetPlatformDisplay? egl.GetPlatformDisplay(0x31DD /* EGL_PLATFORM_SURFACELESS_MESA */,NULL,NULL) : egl.GetDisplay(NULL);
  EGLint_ mj=0, mn=0;
  if(!g_edpy || !egl.Initialize(g_edpy,&mj,&mn)){ fprintf(stderr,"gl provider: %s: eglInitialize failed (0x%x)\n",driver,egl.GetError()); g_edpy=NULL; return 0; }
  if(!egl.BindAPI(0x30A2 /* EGL_OPENGL_API */)){ swr_egl_destroy(); return 0; }
  const EGLint_ ca[]={0x3033 /* SURFACE_TYPE */,0x0001 /* PBUFFER_BIT */,0x3040 /* RENDERABLE_TYPE */,0x0008 /* OPENGL_BIT */,
                      0x3024,8,0x3023,8,0x3022,8,0x3021,8 /* R G B A */,0x3038};
  EGLConfig_ cfg=NULL; EGLint_ nc=0;
  if(!egl.ChooseConfig(g_edpy,ca,&cfg,1,&nc) || nc<1){ fprintf(stderr,"gl provider: %s: no RGBA8 pbuffer config\n",driver); swr_egl_destroy(); return 0; }
  static const int vers[4][2]={{4,6},{4,5},{4,4},{4,3}};
  for(int i=0;i<4 && !g_ectx;i++){
    const EGLint_ xa[]={0x3098 /* MAJOR */,vers[i][0],0x30FB /* MINOR */,vers[i][1],0x30FD /* PROFILE_MASK */,1 /* CORE */,0x3038};
    if((g_ectx=egl.CreateContext(g_edpy,cfg,NULL,xa)))
      for(g_enw=0;g_enw<nworkers && g_enw<4;g_enw++) if(!(g_ewctx[g_enw]=egl.CreateContext(g_edpy,cfg,g_ectx,xa))) break; }
  if(!g_ectx){ fprintf(stderr,"gl provider: %s: no OpenGL 4.3 core context (0x%x)\n",driver,egl.GetError()); swr_egl_destroy(); return 0; }
  const EGLint_ pa[]={0x3057 /* WIDTH */,w,0x3056 /* HEIGHT */,h,0x3038};
  if(!(g_esurf=egl.CreatePbufferSurface(g_edpy,cfg,pa)) || !egl.MakeCurrent(g_edpy,g_esurf,g_esurf,g_ectx)){
    fprintf(stderr,"gl provider: %s: pbuffer %dx%d failed (0x%x)\n",driver,w,h,egl.GetError()); swr_egl_destroy(); return 0; }
  /* Mesa quietly falls back to llvmpipe when zink can't start */
  const char* (*gs)(unsigned)=(const char*(*)(unsigned))swr_egl_proc("glGetString"); const char* rn= gs? gs(0x1F01 /* GL_RENDERER */) : NULL;
  if(!rn || !strstr(rn,driver)){ fprintf(stderr,"gl provider: %s: Mesa gave %s instead\n",driver,rn? rn : "nothing"); swr_egl_destroy(); return 0; }
  return 1; }

/* each compile thread takes the next shared context, without a surface (EGL_KHR_surfaceless_context) */
int swr_egl_worker_current(int k){ return g_edpy && k>=0 && k<g_enw && g_ewctx[k] && egl.MakeCurrent(g_edpy,NULL,NULL,g_ewctx[k]); }

/* reads the w x h corner of framebuffer 0 through two PBOs: this call starts the read of this frame and copies the
   previous one into dst (w*4 bytes per row, bottom row first). 1 = dst holds a frame. GL thread only */
int swr_egl_readback(void* dst, int w, int h){
  static PFNGLMAPBUFFERRANGEPROC map; static PFNGLUNMAPBUFFERPROC unmap; static PFNGLBINDBUFFERPROC bind; static PFNGLBUFFERDATAPROC data;
  static PFNGLGENBUFFERSPROC gen; static PFNGLREADPIXELSPROC rd; static PFNGLBINDFRAMEBUFFERPROC bfb; static PFNGLPIXELSTOREIPROC ps; static PFNGLREADBUFFERPROC rb; static PFNGLGETINTEGERVPROC gi;
  static GLuint pbo[2]; static int pw[2], ph[2], cur;
  if(!map){ map=(PFNGLMAPBUFFERRANGEPROC)swr_egl_proc("glMapBufferRange"); unmap=(PFNGLUNMAPBUFFERPROC)swr_egl_proc("glUnmapBuffer");
    bind=(PFNGLBINDBUFFERPROC)swr_egl_proc("glBindBuffer"); data=(PFNGLBUFFERDATAPROC)swr_egl_proc("glBufferData"); gen=(PFNGLGENBUFFERSPROC)swr_egl_proc("glGenBuffers");
    rd=(PFNGLREADPIXELSPROC)swr_egl_proc("glReadPixels"); bfb=(PFNGLBINDFRAMEBUFFERPROC)swr_egl_proc("glBindFramebuffer"); ps=(PFNGLPIXELSTOREIPROC)swr_egl_proc("glPixelStorei");
    rb=(PFNGLREADBUFFERPROC)swr_egl_proc("glReadBuffer"); gi=(PFNGLGETINTEGERVPROC)swr_egl_proc("glGetIntegerv"); gen(2,pbo); }
  GLint rfb=0, pack=0; gi(GL_READ_FRAMEBUFFER_BINDING,&rfb); gi(GL_PIXEL_PACK_BUFFER_BINDING,&pack);   /* real entry points: p_* may be glq's queued wrappers */
  bfb(GL_READ_FRAMEBUFFER,0); rb(GL_BACK); ps(GL_PACK_ALIGNMENT,4);
  int k=cur; cur^=1;
  bind(GL_PIXEL_PACK_BUFFER,pbo[k]);
  if(pw[k]!=w || ph[k]!=h){ data(GL_PIXEL_PACK_BUFFER,(GLsizeiptr)w*h*4,NULL,GL_STREAM_READ); pw[k]=w; ph[k]=h; }
  rd(0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,(void*)0);
  int got=0;
  if(pw[cur]==w && ph[cur]==h){ bind(GL_PIXEL_PACK_BUFFER,pbo[cur]);
    void* m=map(GL_PIXEL_PACK_BUFFER,0,(GLsizeiptr)w*h*4,GL_MAP_READ_BIT); if(m){ memcpy(dst,m,(size_t)w*h*4); unmap(GL_PIXEL_PACK_BUFFER); got=1; } }
  bind(GL_PIXEL_PACK_BUFFER,(GLuint)pack); bfb(GL_READ_FRAMEBUFFER,(GLuint)rfb);
  return got; }
#endif
