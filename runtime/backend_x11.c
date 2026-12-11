/* SwitchRecomp - Copyright 2026 MZ Labs
   Licensed under the GNU Affero General Public License v3.0, see LICENSE.txt and NOTICE.txt.
   Forks and derived works have to keep the credit to SwitchRecomp by MZ Labs and the startup screen. */
/* X11 + GLX 4.3 backend, the linux version of backend_win32.c (wayland desktops run it through XWayland).
   controllers come from SDL2, loaded at run time like XInput on windows. F3 screenshot F4 fps limit F5
   trace F7 full res screenshot F8 fast-forward F11/Alt+Enter fullscreen, Esc (or Back+Start on a pad) the in-game menu
   (menu.cpp). the Xvfb tests run on this too (screenshots, scripted input); SWR_BACKGROUND=1 shows no window at all:
   the game draws into an offscreen GLX pbuffer and the real keyboard and pads are left alone */
#include "rt.h"
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/XKBlib.h>
#include <X11/keysym.h>
#include <GL/glx.h>
#include <dlfcn.h>
#include <time.h>

static Display* dpy; static Window win; static Atom wm_delete, a_state, a_fs; static Cursor g_blank;
static volatile int g_ww=1280, g_wh=720; static int g_fullscreen=0, g_want_fs=1;
static int g_seconds=0, g_maxframes=-1; static char g_shot[1024]; static u64 g_start; static u64 g_press=0, g_press_at=0, g_press_len=300;
static char g_script[8192]; static char g_title[256]; static volatile int g_shot_req;
static u64 keys_held;
extern int g_opt_fps;
static int g_pad_multi=1;   /* multi_controller=1: one controller per player (as on Windows); 0: the first pad is player 1 */
static int g_bg; static GLXPbuffer g_pb; static volatile int g_fs_req=-1; static unsigned g_pad_xi; static int g_pad_conn;
extern int menu_is_open(void); extern void menu_toggle(void); extern void menu_key(int,int); extern void menu_char(unsigned);
extern void menu_mouse_pos(int,int); extern void menu_mouse_button(int,int); extern void menu_wheel(float); extern void menu_pad(unsigned,int);
extern void menu_draw_gl(void);

void backend_ini(const char* k, const char* v){
  if(!strcmp(k,"fullscreen")) g_want_fs=atoi(v);
  else if(!strcmp(k,"seconds")) g_seconds=atoi(v);
  else if(!strcmp(k,"frames")) g_maxframes=atoi(v);
  else if(!strcmp(k,"shot")) strncpy(g_shot,v,1023);
  else if(!strcmp(k,"press")) g_press=strtoull(v,NULL,16);
  else if(!strcmp(k,"press_at")) g_press_at=strtoull(v,NULL,10);
  else if(!strcmp(k,"press_len")) g_press_len=strtoull(v,NULL,10);
  else if(!strcmp(k,"script")) strncpy(g_script,v,8191);
  else if(!strcmp(k,"multi_controller")) g_pad_multi=atoi(v)!=0;
  else if(!strcmp(k,"renderer")){   /* opengl (default), vulkan (the NVN layer, runtime/nvn) or eden (edenvk.h) */
    int nv= !strcmp(v,"vulkan");
#ifdef SWR_HAVE_NVN
    if(nv && !getenv("SWR_GPU")){ setenv("SWR_GPU","nvn",1); if(!getenv("NXRT_GFX")) setenv("NXRT_GFX","vulkan",1); }
#else
    if(nv) v="eden";
#endif
    extern int g_edenvk_want; g_edenvk_want= !strcmp(v,"eden"); }
}

/* renderer=vulkan: what the Vulkan surface is made from (1 = Xlib) */
int backend_vk_window(void** display, void** surface, int* w, int* h){
  /* its own connection: the Vulkan driver's WSI and GLX on one Display from two threads ended in "XIO: fatal IO error 11" */
  static Display* vdpy; if(!vdpy) vdpy=XOpenDisplay(NULL); if(!vdpy) return 0;
  *display=vdpy; *surface=(void*)(uintptr_t)win; *w=g_ww; *h=g_wh; return 1; }

int video_has_gl(void){ return 1; }

/* ---------------------------------------------------------------- SDL2 game controllers, loaded dynamically */
typedef void SDLGC;
static struct {
  int (*Init)(u32); int (*SetHint)(const char*, const char*); int (*NumJoysticks)(void); int (*IsGameController)(int);
  SDLGC* (*Open)(int); int (*Attached)(SDLGC*); void (*Close)(SDLGC*); void (*Update)(void);
  u8 (*Button)(SDLGC*, int); i16 (*Axis)(SDLGC*, int); const char* (*Name)(SDLGC*);
  int (*Type)(SDLGC*);   /* SDL_GameControllerGetType, SDL 2.0.12+; may be missing */
  int (*DevID)(int); void* (*Joy)(SDLGC*); int (*JoyID)(void*);   /* instance ids, to tell open pads apart; may be missing */
} sdl;

/* local multiplayer: a new pad takes the first free slot and keeps it while connected; slot i is player i+1.
   Without SDL instance ids only one pad is opened */
static SDLGC* g_pads[WIN_PAD_PLAYERS]; static int g_pad_id[WIN_PAD_PLAYERS]; static u64 g_pad_scan;
static volatile int g_pad_kind;   /* the menu's button pictures: 1 Xbox, 2 PlayStation 4, 3 PlayStation 5, 4 Switch */
int backend_pad_kind(void){ return g_pad_conn? g_pad_kind : 0; }
extern unsigned long long padbind_bits(unsigned phys);

static void sdl_load(void){
  void* h=dlopen("libSDL2-2.0.so.0",RTLD_NOW|RTLD_LOCAL); if(!h) h=dlopen("libSDL2.so",RTLD_NOW|RTLD_LOCAL);
  if(!h){ char p[1200]; snprintf(p,sizeof p,"%s../lib/libSDL2-2.0.so.0",g_exedir); h=dlopen(p,RTLD_NOW|RTLD_LOCAL); }   /* the release's lib/ */
  if(!h){ LOG("controllers: SDL2 not found (install libsdl2), keyboard only\n"); return; }
  void** f[]={(void**)&sdl.Init,(void**)&sdl.SetHint,(void**)&sdl.NumJoysticks,(void**)&sdl.IsGameController,(void**)&sdl.Open,(void**)&sdl.Attached,
              (void**)&sdl.Close,(void**)&sdl.Update,(void**)&sdl.Button,(void**)&sdl.Axis,(void**)&sdl.Name};
  const char* n[]={"SDL_Init","SDL_SetHint","SDL_NumJoysticks","SDL_IsGameController","SDL_GameControllerOpen","SDL_GameControllerGetAttached",
                   "SDL_GameControllerClose","SDL_GameControllerUpdate","SDL_GameControllerGetButton","SDL_GameControllerGetAxis","SDL_GameControllerName"};
  for(int i=0;i<11;i++){ *f[i]=dlsym(h,n[i]); if(!*f[i]){ memset(&sdl,0,sizeof sdl); return; } }
  *(void**)&sdl.Type=dlsym(h,"SDL_GameControllerGetType");
  *(void**)&sdl.DevID=dlsym(h,"SDL_JoystickGetDeviceInstanceID"); *(void**)&sdl.Joy=dlsym(h,"SDL_GameControllerGetJoystick");
  *(void**)&sdl.JoyID=dlsym(h,"SDL_JoystickInstanceID");
  if(!sdl.Joy || !sdl.JoyID) sdl.DevID=NULL;
  /* buttons by position like on windows, also for nintendo controllers that SDL would map by label */
  sdl.SetHint("SDL_GAMECONTROLLER_USE_BUTTON_LABELS","0");
  sdl.SetHint("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS","1");
  if(sdl.Init(0x2000 /* SDL_INIT_GAMECONTROLLER */)){ memset(&sdl,0,sizeof sdl); return; }
}

static i32 dz(i32 v){ return (v>-7000 && v<7000)? 0 : v; }

static void pad_scan(void){
  int n=sdl.NumJoysticks();
  for(int i=0;i<n;i++){ if(!sdl.IsGameController(i)) continue;
    int id= sdl.DevID? sdl.DevID(i) : -1, open=0, slot=-1;
    for(int k=0;k<WIN_PAD_PLAYERS;k++){ if(g_pads[k] && (!sdl.DevID || g_pad_id[k]==id)) open=1; if(!g_pads[k] && slot<0) slot=k; }
    if(open || slot<0 || !(g_pads[slot]=sdl.Open(i))) continue;
    g_pad_id[slot]= sdl.DevID? sdl.JoyID(sdl.Joy(g_pads[slot])) : -1;
    LOG("controllers: %s: player %d\n",sdl.Name(g_pads[slot])? sdl.Name(g_pads[slot]) : "connected",slot+1); } }

/* pad g's buttons as XInput bits and its sticks (Switch's Y axes, up positive) */
static unsigned pad_read(SDLGC* g, i32 st[4]){
  /* SDL names buttons by Xbox position (A bottom, B right, X left, Y top): turned into XInput bits, LT/RT as
     0x10000/0x20000, and each Switch button reads the controller button set in [Controller] (main.c: padbind_bits) */
  static const struct { int sdl; unsigned xi; } xm[]={{11,0x1},{12,0x2},{13,0x4},{14,0x8},{6,0x10},{4,0x20},{7,0x40},{8,0x80},{9,0x100},{10,0x200},{0,0x1000},{1,0x2000},{2,0x4000},{3,0x8000}};
  unsigned xi=0; for(unsigned i=0;i<sizeof xm/sizeof xm[0];i++) if(sdl.Button(g,xm[i].sdl)) xi|=xm[i].xi;
  if(sdl.Axis(g,4)>7700) xi|=0x10000; if(sdl.Axis(g,5)>7700) xi|=0x20000;
  /* SDL's Y axes point down, the Switch's up */
  st[0]=sdl.Axis(g,0); st[1]=-(i32)sdl.Axis(g,1); st[2]=sdl.Axis(g,2); st[3]=-(i32)sdl.Axis(g,3);
  if(st[1]>32767) st[1]=32767; if(st[3]>32767) st[3]=32767;
  return xi; }

/* local multiplayer, as on Windows: player 1's pad goes into b and the sticks, players 2-8 into g_pad_player (svc_hid.c) */
static void pad_poll(u64* b, i32* lx, i32* ly, i32* rx, i32* ry){
  if(sdl.Init){
    sdl.Update();
    for(int k=0;k<WIN_PAD_PLAYERS;k++) if(g_pads[k] && !sdl.Attached(g_pads[k])){ sdl.Close(g_pads[k]); g_pads[k]=NULL; LOG("controllers: player %d's controller disconnected\n",k+1); }
    u64 now=plat_ns(); if(now-g_pad_scan>=1000000000ull){ g_pad_scan=now; pad_scan(); }
  }
  u32 players=0; int menu_slot=-1; unsigned menu_xi=0;
  PadState pads[WIN_PAD_PLAYERS]; memset(pads,0,sizeof pads);
  for(int k=0;k<WIN_PAD_PLAYERS;k++){ if(!g_pads[k]) continue;
    i32 st[4]; unsigned xi=pad_read(g_pads[k],st);
    if(menu_slot<0){ menu_slot=k; menu_xi=xi;   /* the menu follows the lowest player with a pad; its left stick moves like the d-pad */
      if(st[1]>16000) menu_xi|=0x40000; if(st[1]<-16000) menu_xi|=0x80000; if(st[0]<-16000) menu_xi|=0x100000; if(st[0]>16000) menu_xi|=0x200000; }
    if(!g_pad_multi && players) continue;   /* multi_controller=0: the first pad is player 1 */
    int p= g_pad_multi? k : 0;
    pads[p].buttons=padbind_bits(xi); pads[p].lx=dz(st[0]); pads[p].ly=dz(st[1]); pads[p].rx=dz(st[2]); pads[p].ry=dz(st[3]);
    players|=1u<<p; }
  g_pad_xi=menu_xi; g_pad_conn= menu_slot>=0;
  if(menu_slot>=0){ int t=sdl.Type? sdl.Type(g_pads[menu_slot]) : 0; g_pad_kind= t==3 || t==4? 2 : t==7? 3 : t==5 || (t>=11 && t<=13)? 4 : 1; }
  { extern int g_pad_icons_xbox; extern const char* ini_value(const char*, const char*);   /* the on-screen button icons follow the default layout, as on Windows */
    __atomic_store_n(&g_pad_icons_xbox,atoi(ini_value("pad_buttons","0"))!=1,__ATOMIC_RELAXED); }
  { /* SWR_VIRTUAL_PADS=N (tests): players 2..N+1 have a controller that presses nothing */
    static int virt=-1; if(virt<0){ const char* e=getenv("SWR_VIRTUAL_PADS"); virt= e? atoi(e) : 0; if(virt>WIN_PAD_PLAYERS-1) virt=WIN_PAD_PLAYERS-1; if(virt<0) virt=0; }
    for(int p=1;p<=virt;p++) players|=1u<<p; }
  if(players&1){ *b|=pads[0].buttons; if(!*lx && !*ly){ *lx=pads[0].lx; *ly=pads[0].ly; } if(!*rx && !*ry){ *rx=pads[0].rx; *ry=pads[0].ry; } }
  for(int p=1;p<WIN_PAD_PLAYERS;p++){ PadState z={0}; g_pad_player[p]= (players>>p&1) && !menu_is_open()? pads[p] : z; }   /* the menu holds every player's input */
  { static u32 said=1; u32 now_players=players|1u; if(now_players!=said){ said=now_players; LOG("input: players with a controller %x\n",now_players); } }
  __atomic_store_n(&g_pad_players,players|1u,__ATOMIC_RELAXED);
}

/* ---------------------------------------------------------------- window */
static void set_fullscreen(int on){
  if(on==g_fullscreen) return;
  XEvent e; memset(&e,0,sizeof e); e.xclient.type=ClientMessage; e.xclient.window=win; e.xclient.message_type=a_state; e.xclient.format=32;
  e.xclient.data.l[0]=on? 1 : 0; e.xclient.data.l[1]=(long)a_fs; e.xclient.data.l[3]=1;
  XSendEvent(dpy,DefaultRootWindow(dpy),False,SubstructureRedirectMask|SubstructureNotifyMask,&e);
  if(on) XDefineCursor(dpy,win,g_blank); else XUndefineCursor(dpy,win);
  XFlush(dpy); g_fullscreen=on; }

static void set_title(const char* status){
  char speed[32]="", title[416];
  if(swr_speed_available()) snprintf(speed,sizeof speed,"  |  Speed: %dx",swr_speed());
  snprintf(title,sizeof title,"%s%s%s%s",g_title,speed,status? "  |  " : "",status? status : "");
  XStoreName(dpy,win,title);
  XFlush(dpy);
}

void video_init(const char* title){
  snprintf(g_title,sizeof g_title,"%s - SwitchRecomp",title);
  XInitThreads();
  /* let mesa run its own glthread so the driver work isn't on our GPU thread (deck, AMD/intel on linux) */
  if(!getenv("SWR_NO_GLTHREAD")) setenv("mesa_glthread","true",0);
  { const char* e=getenv("SWR_BACKGROUND"); g_bg= e && *e=='1'; }
  if(g_bg){ g_ww=1920; g_wh=1080; g_want_fs=0; }
  dpy=XOpenDisplay(NULL); if(!dpy) fatal("No X11 display (DISPLAY is not set). Start the game from a desktop session.");
  int scr=DefaultScreen(dpy);
  static int att[]={GLX_X_RENDERABLE,True,GLX_DRAWABLE_TYPE,GLX_WINDOW_BIT|GLX_PBUFFER_BIT,GLX_RENDER_TYPE,GLX_RGBA_BIT,GLX_RED_SIZE,8,GLX_GREEN_SIZE,8,GLX_BLUE_SIZE,8,GLX_ALPHA_SIZE,8,GLX_DEPTH_SIZE,24,GLX_DOUBLEBUFFER,True,None};
  int n=0; GLXFBConfig* fc=glXChooseFBConfig(dpy,scr,att,&n);
  if(!fc||!n){ att[3]=GLX_WINDOW_BIT; fc=glXChooseFBConfig(dpy,scr,att,&n); }
  if(!fc||!n) fatal("Your graphics driver has no OpenGL support for this display (GLX).");
  XVisualInfo* vi=glXGetVisualFromFBConfig(dpy,fc[0]);
  XSetWindowAttributes swa; memset(&swa,0,sizeof swa); swa.colormap=XCreateColormap(dpy,RootWindow(dpy,vi->screen),vi->visual,AllocNone);
  swa.background_pixel=BlackPixel(dpy,scr);
  swa.event_mask=KeyPressMask|KeyReleaseMask|StructureNotifyMask|FocusChangeMask|ButtonPressMask|ButtonReleaseMask|PointerMotionMask;
  win=XCreateWindow(dpy,RootWindow(dpy,vi->screen),0,0,g_ww,g_wh,0,vi->depth,InputOutput,vi->visual,CWColormap|CWEventMask|CWBackPixel,&swa);
  set_title(NULL);
  { XClassHint ch={(char*)"switchrecomp",(char*)"SwitchRecomp"}; XSetClassHint(dpy,win,&ch); }
  wm_delete=XInternAtom(dpy,"WM_DELETE_WINDOW",False); XSetWMProtocols(dpy,win,&wm_delete,1);
  a_state=XInternAtom(dpy,"_NET_WM_STATE",False); a_fs=XInternAtom(dpy,"_NET_WM_STATE_FULLSCREEN",False);
  { static char none[8]; XColor black; memset(&black,0,sizeof black);
    Pixmap p=XCreateBitmapFromData(dpy,win,none,8,8); g_blank=XCreatePixmapCursor(dpy,p,p,&black,&black,0,0); XFreePixmap(dpy,p); }
  /* without this X11 sends a release before every auto-repeated press */
  XkbSetDetectableAutoRepeat(dpy,True,NULL);
  /* start fullscreen: the window manager reads the state when the window is mapped */
  if(g_want_fs){ XChangeProperty(dpy,win,a_state,XA_ATOM,32,PropModeReplace,(unsigned char*)&a_fs,1); XDefineCursor(dpy,win,g_blank); g_fullscreen=1; }
  if(g_bg) LOG("window: background mode, nothing on screen (the game draws offscreen; real keyboard and pads ignored)\n");
  else XMapWindow(dpy,win);
  XFlush(dpy);
  if(!g_bg) sdl_load();
  g_start=plat_ns();
  { extern int g_gpu_nvn; if(g_gpu_nvn) return; }   /* renderer=vulkan: the NVN layer draws on this window, no OpenGL */
  extern void gpu_gl_start(void); gpu_gl_start();
}

/* GPU thread */
static GLXContext ctx, wctxs[3]; static GLXFBConfig wfc; static volatile int g_wnext;

static int xerr_ignore(Display* d, XErrorEvent* e){ (void)d;(void)e; return 0; }
static volatile int g_xerr;
static int xerr_note(Display* d, XErrorEvent* e){ (void)d; g_xerr= e->error_code? e->error_code : 1; return 0; }

int backend_gl_create(void){
  int scr=DefaultScreen(dpy);
  static int att[]={GLX_X_RENDERABLE,True,GLX_DRAWABLE_TYPE,GLX_WINDOW_BIT|GLX_PBUFFER_BIT,GLX_RENDER_TYPE,GLX_RGBA_BIT,GLX_RED_SIZE,8,GLX_GREEN_SIZE,8,GLX_BLUE_SIZE,8,GLX_ALPHA_SIZE,8,GLX_DOUBLEBUFFER,True,None};
  int n=0; GLXFBConfig* fc=glXChooseFBConfig(dpy,scr,att,&n);
  if(!fc||!n){ att[3]=GLX_WINDOW_BIT; fc=glXChooseFBConfig(dpy,scr,att,&n); } if(!fc||!n) return 0;
  typedef GLXContext (*CCA)(Display*,GLXFBConfig,GLXContext,Bool,const int*);
  CCA cca=(CCA)glXGetProcAddressARB((const GLubyte*)"glXCreateContextAttribsARB");
  static const int vers[4][2]={{4,6},{4,5},{4,4},{4,3}};
  int (*old)(Display*,XErrorEvent*)=XSetErrorHandler(xerr_ignore);
  for(int i=0;i<4 && !ctx && cca;i++){ int ca[]={0x2091,vers[i][0],0x2092,vers[i][1],0x9126,0x00000001,None}; ctx=cca(dpy,fc[0],NULL,True,ca); XSync(dpy,False);
    if(ctx){ for(int k=0;k<3;k++) wctxs[k]=cca(dpy,fc[0],ctx,True,ca); XSync(dpy,False); } }
  wfc=fc[0];
  XSetErrorHandler(old);
  if(!ctx){ fatal("Your graphics driver does not support OpenGL 4.3.\nPlease update Mesa or your GPU driver."); return 0; }
  /* background mode: an offscreen pbuffer the size of the window, so nothing is ever shown */
  if(g_bg && !getenv("SWR_X11_NO_PBUFFER")){ int pa[]={GLX_PBUFFER_WIDTH,g_ww,GLX_PBUFFER_HEIGHT,g_wh,GLX_PRESERVED_CONTENTS,True,None};
    int (*o)(Display*,XErrorEvent*)=XSetErrorHandler(xerr_note); g_xerr=0;
    g_pb=glXCreatePbuffer(dpy,fc[0],pa); XSync(dpy,False);
    if(g_pb && !g_xerr && !glXMakeContextCurrent(dpy,g_pb,g_pb,ctx)) g_xerr=1;
    XSync(dpy,False); XSetErrorHandler(o);
    if(g_xerr){ g_pb=0; LOG("window: no offscreen pbuffer (X error %d), drawing to the unmapped window\n",g_xerr); } }
  if(!g_pb) glXMakeCurrent(dpy,win,ctx);
  extern int g_opt_vsync;
  typedef void (*SIE)(Display*,GLXDrawable,int); typedef int (*SIM)(unsigned);
  SIE sie=(SIE)glXGetProcAddressARB((const GLubyte*)"glXSwapIntervalEXT"); SIM sim=(SIM)glXGetProcAddressARB((const GLubyte*)"glXSwapIntervalMESA");
  /* not on the pbuffer: GLX only knows the drawable a context is current on (EXT on the window failed with BadWindow) */
  if(g_pb){} else if(sie) sie(dpy,win,g_opt_vsync? 1 : 0); else if(sim) sim(g_opt_vsync? 1 : 0);
  return 1; }

/* Do not run video_init: it maps a game window and starts the guest renderer. */
int backend_compile_context(void){
  dpy=XOpenDisplay(NULL); if(!dpy) return 0;
  int attr[]={GLX_DRAWABLE_TYPE,GLX_PBUFFER_BIT,GLX_RENDER_TYPE,GLX_RGBA_BIT,None}, n=0;
  GLXFBConfig* fc=glXChooseFBConfig(dpy,DefaultScreen(dpy),attr,&n);
  if(!fc || n<1) return 0;
  typedef GLXContext (*CCA)(Display*,GLXFBConfig,GLXContext,Bool,const int*);
  CCA cca=(CCA)glXGetProcAddressARB((const GLubyte*)"glXCreateContextAttribsARB");
  if(!cca){ XFree(fc); return 0; }
  int (*old)(Display*,XErrorEvent*)=XSetErrorHandler(xerr_note);
  for(int v=6; v>=3 && !ctx; --v){
    int ca[]={0x2091,4,0x2092,v,0x9126,1,None};
    g_xerr=0; ctx=cca(dpy,fc[0],NULL,True,ca); XSync(dpy,False); if(g_xerr) ctx=NULL;
  }
  int pa[]={GLX_PBUFFER_WIDTH,1,GLX_PBUFFER_HEIGHT,1,None};
  g_xerr=0; if(ctx) g_pb=glXCreatePbuffer(dpy,fc[0],pa);
  int ok=g_pb && glXMakeContextCurrent(dpy,g_pb,g_pb,ctx);
  XSync(dpy,False); XSetErrorHandler(old); XFree(fc); return ok && !g_xerr;
}

void* backend_gl_proc(const char* n){ return (void*)glXGetProcAddressARB((const GLubyte*)n); }

void backend_gl_swap(void){ menu_draw_gl(); glXSwapBuffers(dpy,g_pb? g_pb : win); }

/* the in-game menu (menu.cpp), from the GL thread: fullscreen goes through the window thread (video_poll) */
void backend_request_fullscreen(int on){ g_fs_req= on!=0; }
int backend_is_fullscreen(void){ return g_fullscreen; }
void backend_request_quit(void){ LOG("window: quit from the menu\n"); g_quit=1; }

/* X11 keys -> the Windows key codes menu.cpp reads */
static int x11_vk(KeySym k){
  switch(k){ case XK_Tab: case XK_ISO_Left_Tab: return 0x09; case XK_Left: return 0x25; case XK_Right: return 0x27; case XK_Up: return 0x26;
    case XK_Down: return 0x28; case XK_Prior: return 0x21; case XK_Next: return 0x22; case XK_Home: return 0x24; case XK_End: return 0x23;
    case XK_Delete: return 0x2E; case XK_BackSpace: return 0x08; case XK_space: return 0x20; case XK_Return: case XK_KP_Enter: return 0x0D;
    case XK_Shift_L: case XK_Shift_R: return 0x10; case XK_Control_L: case XK_Control_R: return 0x11; case XK_Alt_L: case XK_Alt_R: return 0x12; }
  switch(k){ case XK_Insert: return 0x2D; case XK_Pause: return 0x13; case XK_Scroll_Lock: return 0x91; }
  if(k>=XK_F1 && k<=XK_F12) return (int)(0x70+(k-XK_F1));     /* the shortcut keys */
  if(k>=XK_a && k<=XK_z) return (int)('A'+(k-XK_a));          /* letters and digits: the rebindable game keys */
  if(k>=XK_0 && k<=XK_9) return (int)('0'+(k-XK_0));
  return 0; }

/* each compile thread takes the next shared context */
int backend_gl_worker_current(void){
  int k=__atomic_fetch_add(&g_wnext,1,__ATOMIC_ACQ_REL); GLXContext wctx= k<3? wctxs[k] : NULL;
  if(!wctx) return 0; int pa[]={GLX_PBUFFER_WIDTH,4,GLX_PBUFFER_HEIGHT,4,None};
  int (*old)(Display*,XErrorEvent*)=XSetErrorHandler(xerr_ignore); GLXPbuffer pb=glXCreatePbuffer(dpy,wfc,pa); XSync(dpy,False); XSetErrorHandler(old);
  if(pb && glXMakeContextCurrent(dpy,pb,pb,wctx)) return 1;
  return glXMakeContextCurrent(dpy,None,None,wctx)? 1 : 0; }

void backend_window_size(int* w, int* h){ *w=g_ww; *h=g_wh; }

void video_present_rgba(const u32* px, int w, int h, int stride){ extern void gpu_gl_present_cpu(const u32*,int,int,int); gpu_gl_present_cpu(px,w,h,stride); }

/* keys -> HidNpadButton bits, from the [Keyboard] keys of the .ini (main.c), the same as on Windows */
static u64 keymap(KeySym k){ extern unsigned long long keybind_bits(int vk); return keybind_bits(x11_vk(k)); }

/* one-shot keys act on the first press only, not on auto-repeat */
static int key_once(KeySym k, int down){
  static KeySym held[8]; int i;
  for(i=0;i<8;i++) if(held[i]==k) break;
  if(!down){ if(i<8) held[i]=0; return 0; }
  if(i<8) return 0;
  for(i=0;i<8;i++) if(!held[i]){ held[i]=k; break; }
  return 1; }

static void key_down(XKeyEvent* e){
  KeySym k=XLookupKeysym(e,0);
  int once=key_once(k,1);
  if(k==XK_Escape){ if(once){ menu_toggle(); keys_held=0; } return; }
  /* while the menu is open the game gets no keys: they go to the menu, typed text too */
  if(menu_is_open()){ int vk=x11_vk(k); if(vk) menu_key(vk,1);
    char s[16]; KeySym ks; int n=XLookupString(e,s,sizeof s,&ks,NULL);
    for(int i=0;i<n;i++){ unsigned char c=(unsigned char)s[i]; if(c>=32 && c!=127) menu_char(c); }   /* Latin-1 = the code point */
    return; }
  if(k==XK_Return && (e->state&Mod1Mask)){ if(once) set_fullscreen(!g_fullscreen); return; }
  { int a=hotkey_action(x11_vk(k)); if(a>=0){   /* the shortcut keys (Esc menu > Controls > Shortcuts, [Shortcuts] in the .ini) */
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
  while(XPending(dpy)){ XEvent e; XNextEvent(dpy,&e);
    if(e.type==KeyPress) key_down(&e.xkey);
    else if(e.type==KeyRelease){
      KeySym k=XLookupKeysym(&e.xkey,0);
      if(k==XK_F8 && XEventsQueued(dpy,QueuedAfterReading)){
        /* Legacy X11 autorepeat synthesizes a release/press pair with the same timestamp. */
        XEvent next; XPeekEvent(dpy,&next);
        if(next.type==KeyPress && next.xkey.keycode==e.xkey.keycode && next.xkey.time==e.xkey.time) continue;
      }
      key_once(k,0); keys_held&=~keymap(k);
      if(menu_is_open()){ int vk=x11_vk(k); if(vk) menu_key(vk,0); }
    }
    else if(e.type==MotionNotify){ if(menu_is_open()) menu_mouse_pos(e.xmotion.x,e.xmotion.y); }
    else if(e.type==ButtonPress || e.type==ButtonRelease){
      if(menu_is_open()){ int bt=e.xbutton.button, dn=e.type==ButtonPress; menu_mouse_pos(e.xbutton.x,e.xbutton.y);
        if(bt==1) menu_mouse_button(0,dn); else if(bt==3) menu_mouse_button(1,dn); else if(bt==2) menu_mouse_button(2,dn);
        else if(dn && bt==4) menu_wheel(1); else if(dn && bt==5) menu_wheel(-1); } }
    else if(e.type==FocusOut) keys_held=0;
    else if(e.type==ConfigureNotify){ g_ww=e.xconfigure.width>0? e.xconfigure.width : 1; g_wh=e.xconfigure.height>0? e.xconfigure.height : 1; { extern void nvn_window_resized(int,int); nvn_window_resized(g_ww,g_wh); } }
    else if(e.type==ClientMessage && (Atom)e.xclient.data.l[0]==wm_delete){ LOG("window: closed by the user\n"); g_quit=1; } }
  if(g_fs_req>=0){ int r=g_fs_req; g_fs_req=-1; if(!g_bg) set_fullscreen(r); }
  { static int was; int open=menu_is_open(); if(open!=was && g_fullscreen){ if(open) XUndefineCursor(dpy,win); else XDefineCursor(dpy,win,g_blank); XFlush(dpy); } was=open; }
  u64 k=keys_held, b=k&0xFFFFull;
  i32 lx=axis(k,40,42), ly=axis(k,43,41), rx=axis(k,44,46), ry=axis(k,47,45);
  pad_poll(&b,&lx,&ly,&rx,&ry);
  menu_pad(g_pad_xi,g_pad_conn);
  if(menu_is_open()){ b=0; lx=ly=rx=ry=0; }   /* the menu has the keyboard and the pad */
  /* stick-as-button bits 16..23 */
  if(lx<-16000) b|=1ull<<16; if(ly>16000) b|=1ull<<17; if(lx>16000) b|=1ull<<18; if(ly<-16000) b|=1ull<<19;
  if(rx<-16000) b|=1ull<<20; if(ry>16000) b|=1ull<<21; if(rx>16000) b|=1ull<<22; if(ry<-16000) b|=1ull<<23;
  /* test input: --press=hex --press_at=ms, or --script=ms:hex,ms:hex,... */
  u64 el=(plat_ns()-g_start)/1000000ull;
  { static u64 at=~0ull; if(at==~0ull){ const char* e=getenv("SWR_TDUMP_AT"); at= e? strtoull(e,NULL,10)*1000ull : 0; }   /* tests: game thread dump at N s */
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
