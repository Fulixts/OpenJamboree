/* SwitchRecomp - Copyright 2026 MZ Labs
   Licensed under the GNU Affero General Public License v3.0, see LICENSE.txt and NOTICE.txt.
   Forks and derived works have to keep the credit to SwitchRecomp by MZ Labs and the startup screen. */
/* SDL3 backend, the macOS version of backend_x11.c (also builds on Linux). Same keys and pad layout as X11.
   OpenGL 4.3 comes from a provider (SWR_GL_PROVIDER or gl_provider= in the .ini; auto by default):
     native    the SDL window's own GL context, when it gives 4.3+ (Linux; macOS stops at 4.1, so auto skips it there)
     zink      Mesa on Vulkan (macOS: KosmicKrisp on Metal), offscreen through EGL (gl_load.c)
     llvmpipe  Mesa on the CPU, offscreen through EGL
     mesa      zink, then llvmpipe
   The Mesa providers draw into a pbuffer; each swap reads it back (gl_load.c: swr_egl_readback) and the main thread
   shows it with SDL_Renderer (Metal on macOS). F3 screenshot F4 fps limit F5 trace F7 full res screenshot
   F8 fast-forward F11/Alt+Enter fullscreen Esc quit */
#include "rt.h"
#include "glfn.h"
#include <SDL3/SDL.h>
#include <time.h>

static SDL_Window* win; static SDL_Renderer* g_ren; static SDL_Texture* g_tex; static int g_tw, g_th;
static volatile int g_ww=1280, g_wh=720; static int g_fullscreen=0, g_want_fs=1;
static int g_seconds=0, g_maxframes=-1; static char g_shot[1024]; static u64 g_start; static u64 g_press=0, g_press_at=0, g_press_len=300;
static char g_script[8192]; static char g_title[256]; static volatile int g_shot_req;
static u64 keys_held; static int g_bg;
static char g_provider[32]="auto"; static int g_native;   /* 1: SDL's GL context, 0: Mesa offscreen */
static SDL_GLContext g_ctx, g_wctx[3]; static volatile int g_wnext;
static int g_pbw, g_pbh;   /* Mesa: offscreen framebuffer size, the most the window can show 1:1 */
static u32* g_frame; static int g_fw, g_fh; static volatile int g_frame_new; static PMutex g_frame_lock;
extern int g_opt_fps, g_opt_vsync;

void backend_ini(const char* k, const char* v){
  if(!strcmp(k,"fullscreen")) g_want_fs=atoi(v);
  else if(!strcmp(k,"seconds")) g_seconds=atoi(v);
  else if(!strcmp(k,"frames")) g_maxframes=atoi(v);
  else if(!strcmp(k,"shot")) strncpy(g_shot,v,1023);
  else if(!strcmp(k,"press")) g_press=strtoull(v,NULL,16);
  else if(!strcmp(k,"press_at")) g_press_at=strtoull(v,NULL,10);
  else if(!strcmp(k,"press_len")) g_press_len=strtoull(v,NULL,10);
  else if(!strcmp(k,"script")) strncpy(g_script,v,8191);
  else if(!strcmp(k,"gl_provider")) snprintf(g_provider,sizeof g_provider,"%s",v);
  else if(!strcmp(k,"renderer")){   /* opengl (default), vulkan (the NVN layer, runtime/nvn) or eden (edenvk.h) */
    int nv= !strcmp(v,"vulkan");
#ifdef SWR_HAVE_NVN
    if(nv && !getenv("SWR_GPU")){ setenv("SWR_GPU","nvn",1); if(!getenv("NXRT_GFX")) setenv("NXRT_GFX","vulkan",1); }
#else
    if(nv) v="eden";
#endif
    extern int g_edenvk_want; g_edenvk_want= !strcmp(v,"eden"); }
}

/* renderer=vulkan: no Vulkan surface from this backend yet */
int backend_vk_window(void** display, void** surface, int* w, int* h){ (void)display; (void)surface; (void)w; (void)h; return 0; }

int video_has_gl(void){ return 1; }

/* ---------------------------------------------------------------- game controllers */
static SDL_Gamepad* g_pad_gc;

static i32 dz(i32 v){ return (v>-7000 && v<7000)? 0 : v; }

static void pad_poll(u64* b, i32* lx, i32* ly, i32* rx, i32* ry){
  if(!g_pad_gc || g_bg) return;
  SDL_Gamepad* g=g_pad_gc;
  /* SDL3 names buttons by position: south, east, west, north (same numbers as SDL2's A, B, X, Y) */
  static const struct { int sdl, bit; } m[]={{1,0},{0,1},{3,2},{2,3},{7,4},{8,5},{9,6},{10,7},{6,10},{4,11},{13,12},{11,13},{14,14},{12,15}};
  for(unsigned i=0;i<sizeof m/sizeof m[0];i++) if(SDL_GetGamepadButton(g,(SDL_GamepadButton)m[i].sdl)) *b|=1ull<<m[i].bit;
  if(SDL_GetGamepadAxis(g,SDL_GAMEPAD_AXIS_LEFT_TRIGGER)>7700) *b|=1ull<<8; if(SDL_GetGamepadAxis(g,SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)>7700) *b|=1ull<<9;
  /* SDL's Y axes point down, the Switch's up */
  i32 x=SDL_GetGamepadAxis(g,SDL_GAMEPAD_AXIS_LEFTX), y=-(i32)SDL_GetGamepadAxis(g,SDL_GAMEPAD_AXIS_LEFTY);
  i32 x2=SDL_GetGamepadAxis(g,SDL_GAMEPAD_AXIS_RIGHTX), y2=-(i32)SDL_GetGamepadAxis(g,SDL_GAMEPAD_AXIS_RIGHTY);
  if(y>32767) y=32767; if(y2>32767) y2=32767;
  if(!*lx && !*ly){ *lx=dz(x); *ly=dz(y); } if(!*rx && !*ry){ *rx=dz(x2); *ry=dz(y2); }
}

/* ---------------------------------------------------------------- window */
static void set_fullscreen(int on){
  if(on==g_fullscreen) return;
  SDL_SetWindowFullscreen(win,on!=0);
  if(on) SDL_HideCursor(); else SDL_ShowCursor();
  g_fullscreen=on; }

static void set_title(const char* status){
  char speed[32]="", title[416];
  if(swr_speed_available()) snprintf(speed,sizeof speed,"  |  Speed: %dx",swr_speed());
  snprintf(title,sizeof title,"%s%s%s%s",g_title,speed,status? "  |  " : "",status? status : "");
  SDL_SetWindowTitle(win,title);
}

/* native provider: a 4.3 core context on the window, made here (main thread) and used on the GL thread */
static int native_try(void){
  if(!(g_ctx=SDL_GL_CreateContext(win))){ LOG("gl provider: native: no OpenGL 4.3 context (%s)\n",SDL_GetError()); return 0; }
  SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT,1);
  for(int k=0;k<3;k++){ g_wctx[k]=SDL_GL_CreateContext(win); SDL_GL_MakeCurrent(win,g_ctx); }
  SDL_GL_MakeCurrent(win,NULL);
  return 1; }

void video_init(const char* title){
  snprintf(g_title,sizeof g_title,"%s - SwitchRecomp",title);
  { const char* e=getenv("SWR_BACKGROUND"); g_bg= e && *e=='1'; }   /* tests: hidden window, real pads ignored */
  { const char* e=getenv("SWR_GL_PROVIDER"); if(e && *e) snprintf(g_provider,sizeof g_provider,"%s",e); }
  pm_init(&g_frame_lock);
  SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS,"1");
  if(!SDL_Init(SDL_INIT_VIDEO|SDL_INIT_GAMEPAD)) fatal("SDL could not start the video system: %s",SDL_GetError());
  extern int g_gpu_nvn;
  int auto_= !strcmp(g_provider,"auto");
#if defined(__APPLE__)
  int want_native= !strcmp(g_provider,"native");   /* macOS OpenGL stops at 4.1 */
#else
  int want_native= auto_ || !strcmp(g_provider,"native");
#endif
  if(!want_native && !auto_ && strcmp(g_provider,"mesa") && strcmp(g_provider,"zink") && strcmp(g_provider,"llvmpipe"))
    fatal("gl_provider=%s is not one of auto, native, mesa, zink, llvmpipe.",g_provider);
  /* before the window: X11 picks the pixel format when the window is made */
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,SDL_GL_CONTEXT_PROFILE_CORE);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION,4); SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION,3);
  SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER,1);
  SDL_WindowFlags fl=SDL_WINDOW_RESIZABLE|SDL_WINDOW_HIGH_PIXEL_DENSITY|(want_native && !g_gpu_nvn? SDL_WINDOW_OPENGL : 0)|(g_bg? SDL_WINDOW_HIDDEN : 0);
  if(!(win=SDL_CreateWindow(g_title,1280,720,fl))) fatal("SDL could not open a window: %s",SDL_GetError());
  set_title(NULL);
  if(g_want_fs && !g_bg) set_fullscreen(1);
  { int w=0, h=0; SDL_GetWindowSizeInPixels(win,&w,&h); if(w>0 && h>0){ g_ww=w; g_wh=h; } }
  g_start=plat_ns();
  if(g_gpu_nvn) return;   /* renderer=vulkan: the NVN layer draws, no OpenGL */
  g_native= want_native && native_try();
  if(!g_native && !strcmp(g_provider,"native")) fatal("gl_provider=native: this system's OpenGL has no 4.3 core context.\nUse gl_provider=auto (Mesa).");
  if(g_native) LOG("gl provider: native (SDL window context)\n");
  else {
    if(!(g_ren=SDL_CreateRenderer(win,NULL))) fatal("SDL could not create a renderer for the window: %s",SDL_GetError());
    SDL_SetRenderVSync(g_ren,g_opt_vsync? 1 : 0);
    /* shortcut: the offscreen framebuffer is sized once to the display the window starts on; a bigger display
       later gets the image scaled up. Recreate the pbuffer on resize if that matters */
    const SDL_DisplayMode* dm=SDL_GetDesktopDisplayMode(SDL_GetDisplayForWindow(win));
    float pd= dm && dm->pixel_density>0? dm->pixel_density : 1.f;
    g_pbw= dm? (int)(dm->w*pd) : 1920; g_pbh= dm? (int)(dm->h*pd) : 1080;
    if(g_pbw<1280) g_pbw=1280; if(g_pbh<720) g_pbh=720;
    LOG("gl provider: %s through Mesa, offscreen %dx%d, shown with SDL_Renderer %s\n",g_provider,g_pbw,g_pbh,SDL_GetRendererName(g_ren)); }
  extern void gpu_gl_start(void); gpu_gl_start();
}

/* GL thread */
int backend_gl_create(void){
  if(g_native){
    if(!SDL_GL_MakeCurrent(win,g_ctx)) return 0;
    SDL_GL_SetSwapInterval(g_opt_vsync? 1 : 0);
    return 1; }
  const char* chain[2]={g_provider,NULL};
  if(!strcmp(g_provider,"auto") || !strcmp(g_provider,"mesa")){ chain[0]="zink"; chain[1]="llvmpipe"; }
  for(int i=0;i<2 && chain[i];i++) if(swr_egl_create(chain[i],g_pbw,g_pbh,3)){
    const char* (*gs)(unsigned)=(const char*(*)(unsigned))swr_egl_proc("glGetString");
    LOG("gl provider: Mesa %s: %s / %s\n",chain[i],gs(GL_VERSION),gs(GL_RENDERER));
    if(!strcmp(chain[i],"llvmpipe")) WARN("gl provider: llvmpipe draws on the CPU, expect a low frame rate\n");
    return 1; }
  fatal("No OpenGL 4.3 provider worked (gl_provider=%s).\n"
#if defined(__APPLE__)
        "macOS needs Mesa: brew install mesa (zink on KosmicKrisp needs macOS 26), or SWR_MESA_DIR=<a Mesa build>."
#else
        "Update Mesa or your GPU driver."
#endif
        ,g_provider);
  return 0; }

int backend_compile_context(void){
  const char* provider=getenv("SWR_GL_PROVIDER"); if(!provider || !*provider) provider=g_provider;
  int auto_=!strcmp(provider,"auto");
  int native=!strcmp(provider,"native");
#ifndef __APPLE__
  native|=auto_;
#endif
  if(native && SDL_Init(SDL_INIT_VIDEO)){
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION,4); SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION,3);
    win=SDL_CreateWindow("",1,1,SDL_WINDOW_OPENGL|SDL_WINDOW_HIDDEN);
    if(win && (g_ctx=SDL_GL_CreateContext(win)) && SDL_GL_MakeCurrent(win,g_ctx)){ g_native=1; return 1; }
  }
  if(auto_ || !strcmp(provider,"mesa")) return swr_egl_create("zink",1,1,0) || swr_egl_create("llvmpipe",1,1,0);
  if(!strcmp(provider,"zink") || !strcmp(provider,"llvmpipe")) return swr_egl_create(provider,1,1,0);
  return 0;
}

void* backend_gl_proc(const char* n){ return g_native? (void*)SDL_GL_GetProcAddress(n) : swr_egl_proc(n); }

void backend_window_size(int* w, int* h){
  *w=g_ww; *h=g_wh;
  if(!g_native && g_pbw){ if(*w>g_pbw) *w=g_pbw; if(*h>g_pbh) *h=g_pbh; } }

void backend_gl_swap(void){
  if(g_native){ SDL_GL_SwapWindow(win); return; }
  int w, h; backend_window_size(&w,&h);
  pm_lock(&g_frame_lock);
  if(g_fw!=w || g_fh!=h){ free(g_frame); g_frame=malloc((size_t)w*h*4); g_fw=w; g_fh=h; }
  if(g_frame && swr_egl_readback(g_frame,w,h)) g_frame_new=1;
  pm_unlock(&g_frame_lock); }

/* each compile thread takes the next shared context */
int backend_gl_worker_current(void){
  int k=__atomic_fetch_add(&g_wnext,1,__ATOMIC_ACQ_REL);
  if(!g_native) return swr_egl_worker_current(k);
  return k<3 && g_wctx[k] && SDL_GL_MakeCurrent(win,g_wctx[k]); }

void video_present_rgba(const u32* px, int w, int h, int stride){ extern void gpu_gl_present_cpu(const u32*,int,int,int); gpu_gl_present_cpu(px,w,h,stride); }

/* main thread: the last read-back frame to the window (rows come bottom first) */
static void show_frame(void){
  if(!g_ren || !g_frame_new) return;
  pm_lock(&g_frame_lock);
  if(!g_tex || g_tw!=g_fw || g_th!=g_fh){ if(g_tex) SDL_DestroyTexture(g_tex);
    g_tex=SDL_CreateTexture(g_ren,SDL_PIXELFORMAT_RGBA32,SDL_TEXTUREACCESS_STREAMING,g_fw,g_fh); g_tw=g_fw; g_th=g_fh; }
  if(g_tex) SDL_UpdateTexture(g_tex,NULL,g_frame,g_fw*4);
  g_frame_new=0;
  pm_unlock(&g_frame_lock);
  SDL_SetRenderDrawColor(g_ren,0,0,0,255); SDL_RenderClear(g_ren);
  if(g_tex) SDL_RenderTextureRotated(g_ren,g_tex,NULL,NULL,0,NULL,SDL_FLIP_VERTICAL);
  SDL_RenderPresent(g_ren); }

/* keys -> HidNpadButton bits, the same layout as on Windows */
static u64 keymap(SDL_Keycode k){
  switch(k){ case SDLK_X: case SDLK_SPACE: return 1ull<<0; /* A */ case SDLK_Z: return 1ull<<1; /* B */ case SDLK_C: return 1ull<<2; /* X */ case SDLK_V: return 1ull<<3; /* Y */
    case SDLK_Q: return 1ull<<6; /* L */ case SDLK_E: return 1ull<<7; /* R */ case SDLK_1: return 1ull<<8; /* ZL */ case SDLK_3: return 1ull<<9; /* ZR */
    case SDLK_RETURN: case SDLK_KP_ENTER: return 1ull<<10; /* + */ case SDLK_BACKSPACE: return 1ull<<11; /* - */
    case SDLK_LEFT: return 1ull<<12; case SDLK_UP: return 1ull<<13; case SDLK_RIGHT: return 1ull<<14; case SDLK_DOWN: return 1ull<<15;
    /* stick keys, turned into axes later */
    case SDLK_A: return 1ull<<40; case SDLK_W: return 1ull<<41; case SDLK_D: return 1ull<<42; case SDLK_S: return 1ull<<43;
    case SDLK_J: return 1ull<<44; case SDLK_I: return 1ull<<45; case SDLK_L: return 1ull<<46; case SDLK_K: return 1ull<<47; }
  return 0; }

/* the shortcut keys in Windows key codes, like main.c's [Shortcuts] */
static int sdl_vk(SDL_Keycode k){
  if(k>=SDLK_F1 && k<=SDLK_F12) return (int)(0x70+(k-SDLK_F1));
  switch(k){ case SDLK_INSERT: return 0x2D; case SDLK_DELETE: return 0x2E; case SDLK_HOME: return 0x24; case SDLK_END: return 0x23;
    case SDLK_PAGEUP: return 0x21; case SDLK_PAGEDOWN: return 0x22; case SDLK_PAUSE: return 0x13; case SDLK_SCROLLLOCK: return 0x91; }
  return 0; }

static void key_down(const SDL_KeyboardEvent* e){
  SDL_Keycode k=e->key; int once=!e->repeat;
  if(k==SDLK_RETURN && (e->mod&SDL_KMOD_ALT)){ if(once) set_fullscreen(!g_fullscreen); return; }
  if(k==SDLK_ESCAPE){ g_quit=1; return; }
  { int a=hotkey_action(sdl_vk(k)); if(a>=0){   /* the shortcut keys (Esc menu > Controls > Shortcuts, [Shortcuts] in the .ini) */
    if(!once) return;
    switch(a){
      case HK_FULLSCREEN: set_fullscreen(!g_fullscreen); break;
      case HK_SHOT: g_shot_req=1; break;
      case HK_RECORD: LOG("video recording is only available on Windows\n"); break;
      case HK_FF: if(swr_speed_cycle()) set_title(NULL); break;
      case HK_NORMAL: if(swr_speed_normal()) set_title(NULL); break;
      case HK_CAPTURE: { extern volatile int g_png_capture_req; g_png_capture_req=1; break; }
      case HK_TRACE: { extern void gpu_gl_dump_rts(void); extern void kernel_dump_threads(void); extern __thread FILE* g_log_redirect;
        plat_mkdir("captures"); FILE* f=fopen("captures/threads.txt","w");   /* written next to the trace */
        if(f){ g_log_redirect=f; kernel_dump_threads(); g_log_redirect=NULL; fclose(f); }
        kernel_dump_threads(); gpu_gl_dump_rts(); break; }
      case HK_JOYCON: set_title(hotkey_joycon_toggle()); break;
      case HK_FPS: set_title(hotkey_fps_toggle()); break; }
    return; } }
  keys_held|=keymap(k); }

static i32 axis(u64 b, int neg, int pos){ return ((b>>pos)&1? 32767:0) - ((b>>neg)&1? 32767:0); }

void video_poll(void){
  SDL_Event e;
  while(SDL_PollEvent(&e)) switch(e.type){
    case SDL_EVENT_KEY_DOWN: if(!g_bg) key_down(&e.key); break;
    case SDL_EVENT_KEY_UP: keys_held&=~keymap(e.key.key); break;
    case SDL_EVENT_WINDOW_FOCUS_LOST: keys_held=0; break;
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: g_ww=e.window.data1>0? e.window.data1 : 1; g_wh=e.window.data2>0? e.window.data2 : 1;
      { extern void nvn_window_resized(int,int); nvn_window_resized(g_ww,g_wh); } break;
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED: case SDL_EVENT_QUIT: LOG("window: closed by the user\n"); g_quit=1; break;
    case SDL_EVENT_GAMEPAD_ADDED: if(!g_pad_gc && (g_pad_gc=SDL_OpenGamepad(e.gdevice.which))){ const char* n=SDL_GetGamepadName(g_pad_gc); LOG("controllers: %s\n",n? n : "connected"); } break;
    case SDL_EVENT_GAMEPAD_REMOVED: if(g_pad_gc && SDL_GetGamepadID(g_pad_gc)==e.gdevice.which){ SDL_CloseGamepad(g_pad_gc); g_pad_gc=NULL; LOG("controllers: disconnected\n"); } break; }
  show_frame();
  u64 k=keys_held, b=k&0xFFFFull;
  i32 lx=axis(k,40,42), ly=axis(k,43,41), rx=axis(k,44,46), ry=axis(k,47,45);
  pad_poll(&b,&lx,&ly,&rx,&ry);
  /* stick-as-button bits 16..23 */
  if(lx<-16000) b|=1ull<<16; if(ly>16000) b|=1ull<<17; if(lx>16000) b|=1ull<<18; if(ly<-16000) b|=1ull<<19;
  if(rx<-16000) b|=1ull<<20; if(ry>16000) b|=1ull<<21; if(rx>16000) b|=1ull<<22; if(ry<-16000) b|=1ull<<23;
  /* test input: --press=hex --press_at=ms, or --script=ms:hex,ms:hex,... */
  u64 el=(plat_ns()-g_start)/1000000ull;
  { static u64 at=~0ull; if(at==~0ull){ const char* ev=getenv("SWR_TDUMP_AT"); at= ev? strtoull(ev,NULL,10)*1000ull : 0; }   /* tests: game thread dump at N s */
    if(at && el>=at){ static int n; const char* ev=getenv("SWR_TDUMP_EVERY"); at= ev && ++n<6? el+strtoull(ev,NULL,10)*1000ull : 0; extern void kernel_dump_threads(void); kernel_dump_threads(); } }
  if(g_press && el>=g_press_at && el<g_press_at+g_press_len) b|=g_press;
  if(g_script[0]){ const char* p=g_script; while(*p){ u64 t=strtoull(p,(char**)&p,10); if(*p!=':') break; p++; u64 m=strtoull(p,(char**)&p,16); if(el>=t && el<t+g_press_len) b|=m; if(*p==',') p++; } }
  g_pad.buttons=b; g_pad.lx=lx; g_pad.ly=ly; g_pad.rx=rx; g_pad.ry=ry;
}

void frontend_frame(void){
  extern u64 gpu_gl_screenshot(const char* path);
  if(g_shot_req){ g_shot_req=0; char p[300]; time_t now=time(NULL); struct tm t; localtime_r(&now,&t); plat_mkdir("captures");
    snprintf(p,sizeof p,"captures/screenshot_%04d%02d%02d_%02d%02d%02d",t.tm_year+1900,t.tm_mon+1,t.tm_mday,t.tm_hour,t.tm_min,t.tm_sec); gpu_gl_screenshot(p); }
  u64 el=plat_ns()-g_start;
  if((g_maxframes>=0 && g_frames>=g_maxframes) || (g_seconds && el>=(u64)g_seconds*1000000000ull)){
    u64 h=gpu_gl_screenshot(g_shot[0]? g_shot : NULL);
    fprintf(stderr,"\nframes=%d hash=%016llx\n",g_frames,(unsigned long long)h);
    extern void save_hints(void); extern void gpu_gl_cache_finish(void); save_hints(); gpu_gl_cache_finish(); fflush(NULL); _exit(0); }
}

int backend_glq_ok(void){ return 1; }   /* GL calls go through glq */

int backend_pick_folder(const char* title, char* out, int n){ (void)title; (void)out; (void)n; return 0; }
