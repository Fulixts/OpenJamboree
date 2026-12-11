/* SwitchRecomp - Copyright 2026 MZ Labs
   Licensed under the GNU Affero General Public License v3.0, see LICENSE.txt and NOTICE.txt.
   Forks and derived works have to keep the credit to SwitchRecomp by MZ Labs and the startup screen. */
/* win32 backend: window, WGL, keyboard, XInput.
   F3 screenshot  F4 fps limit  F11 fullscreen (Esc menu > Controls > Shortcuts moves them), Esc the menu */
#include "rt.h"
#include "audio.h"
#include <windows.h>
#include <math.h>
#include <mmsystem.h>  /* timeBeginPeriod (windows.h leaves it out with WIN32_LEAN_AND_MEAN) */

static HWND g_hwnd; static HDC g_hdc; static HGLRC g_ctx, g_wctx[10]; static volatile int g_wnext;
static volatile int g_ww=1280, g_wh=720; static u64 keys_held; static int g_fullscreen=0, g_want_fs=1;
static WINDOWPLACEMENT g_wp={sizeof(WINDOWPLACEMENT)};

static int g_seconds=0; static char g_shot[1024]; static u64 g_start; static volatile int g_shot_req;
static char g_script[8192];
static HANDLE g_ready;
static volatile LONG g_mouse_mode, g_mouse_invert, g_mouse_dx, g_mouse_dy;
static int g_pad_by_position;   /* pad_buttons=1: Switch positions (xbox B = A); 0: by label (xbox A = A) */
static int g_pad_multi=1;       /* multi_controller=1: one controller per player; 0: every controller is player 1 */
static volatile LONG g_mouse_sensitivity=100; /* Esc menu scale, curved: 10% = 5x, 500% = 1250x */
int g_background;   /* SWR_BACKGROUND=1: tests run off-screen without taking focus (win_thread); audio.c mutes */
static u64 g_mouse_time;
static i32 g_mouse_rx, g_mouse_ry;
extern int menu_is_open(void);
static void mouse_capture(void){
  if(g_background) return;   /* ClipCursor is system-wide: a test window must not free the clip of the user's own game */
  int active=g_mouse_mode && !menu_is_open() &&GetForegroundWindow()==g_hwnd && !IsIconic(g_hwnd);
  if(active){ RECT r; GetClientRect(g_hwnd,&r); MapWindowPoints(g_hwnd,NULL,(POINT*)&r,2); ClipCursor(&r); }
  else ClipCursor(NULL);
  InterlockedExchange(&g_mouse_dx,0); InterlockedExchange(&g_mouse_dy,0);
}

extern int g_opt_fps;

static int g_ls_mode=0; static char g_ls_path[1024];

void backend_ini(const char* k, const char* v){
  if(!strcmp(k,"fullscreen")) g_want_fs=atoi(v);
  else if(!strcmp(k,"lossless_scaling")) g_ls_mode=atoi(v);
  else if(!strcmp(k,"lossless_path")) strncpy(g_ls_path,v,1023);
  else if(!strcmp(k,"seconds")) g_seconds=atoi(v);
  else if(!strcmp(k,"shot")) strncpy(g_shot,v,1023);
  else if(!strcmp(k,"audio_slowdown")) g_opt_audio_slowdown=atoi(v)!=0;
  else if(!strcmp(k,"mouse_right_stick")) g_mouse_mode=atoi(v)!=0;
  else if(!strcmp(k,"mouse_sensitivity")){
    double n=atof(v); if(!(n>0)) n=1; if(n<.1) n=.1; if(n>5) n=5; g_mouse_sensitivity=(LONG)(n*100+.5);
  }
  else if(!strcmp(k,"mouse_invert")) g_mouse_invert=atoi(v)&3;
  else if(!strcmp(k,"pad_buttons")) g_pad_by_position=atoi(v)==1;
  else if(!strcmp(k,"multi_controller")) g_pad_multi=atoi(v)!=0;
  else if(!strcmp(k,"single_joycon")){ extern void hid_set_single(int); hid_set_single(atoi(v)==1); }
  else if(!strcmp(k,"script")) strncpy(g_script,v,8191);
  else if(!strcmp(k,"renderer")){   /* opengl (default), vulkan (the NVN layer, runtime/nvn) or eden (edenvk.h) */
    { static int set_nvn; int nv= !strcmp(v,"vulkan");
#ifdef SWR_HAVE_NVN
      if(nv && !getenv("SWR_GPU")){ _putenv("SWR_GPU=nvn"); if(!getenv("NXRT_GFX")) _putenv("NXRT_GFX=vulkan"); set_nvn=1; }
      else if(!nv && set_nvn){ _putenv("SWR_GPU="); set_nvn=0; }
#else
      if(nv) v="eden";   /* built without the NVN layer: Eden's renderer */
#endif
    }
    extern int g_edenvk_want; static int set_ww; g_edenvk_want= !strcmp(v,"eden");
    /* Vulkan needs to know which guest pages the CPU wrote: guest memory gets reserved with write tracking (read before
       mem_init); a later renderer line that isn't vulkan takes it back */
    if(g_edenvk_want){ if(!getenv("SWR_WW")){ _putenv("SWR_WW=1"); set_ww=1; } }
    else if(set_ww){ _putenv("SWR_WW="); set_ww=0; } }
}

/* renderer=vulkan: the window the Vulkan surface is made on (2 = Win32) */
int backend_vk_window(void** display, void** surface, int* w, int* h){ *display=NULL; *surface=(void*)g_hwnd; *w=g_ww; *h=g_wh; return g_hwnd? 2 : 0; }

int video_has_gl(void){ return 1; }

void win_fatal_box(const char* msg){ MessageBoxA(g_hwnd,msg,"SwitchRecomp",MB_OK|MB_ICONERROR); }

/* asks for the user's dump folder (first start, nothing linked yet). 1 = picked */
#include <shlobj.h>
int backend_pick_folder(const char* title, char* out, int n){
  CoInitializeEx(NULL,COINIT_APARTMENTTHREADED);
  BROWSEINFOA bi; memset(&bi,0,sizeof bi); bi.lpszTitle=title; bi.ulFlags=BIF_RETURNONLYFSDIRS|BIF_NEWDIALOGSTYLE;
  PIDLIST_ABSOLUTE id=SHBrowseForFolderA(&bi); if(!id) return 0;
  char p[MAX_PATH]; int ok=SHGetPathFromIDListA(id,p); CoTaskMemFree(id); if(!ok) return 0;
  snprintf(out,n,"%s",p); return 1; }

/* ---------------------------------------------------------------- XInput, loaded dynamically */
typedef struct { WORD wButtons; BYTE bLeftTrigger, bRightTrigger; SHORT sThumbLX, sThumbLY, sThumbRX, sThumbRY; } XGP;

typedef struct { DWORD dwPacketNumber; XGP Gamepad; } XST;

typedef DWORD (WINAPI *XGetState)(DWORD, XST*);
static XGetState xget;

static void xinput_load(void){
  const char* dl[]={"xinput1_4.dll","xinput1_3.dll","xinput9_1_0.dll"};
  for(int i=0;i<3 && !xget;i++){ HMODULE h=LoadLibraryA(dl[i]); if(h) xget=(XGetState)GetProcAddress(h,"XInputGetState"); }
}

/* PlayStation (DualSense, DualShock 4), Xbox, Switch Pro and other pads through SDL3 (zlib license), loaded at run
   time from SDL3.dll next to the game like XInput. its state is turned into XInput's layout so the mapping below
   stays the same; without SDL3.dll only XInput pads work. all SDL calls happen on the thread that runs video_poll */
typedef int (*SdlInit)(unsigned);
typedef unsigned* (*SdlGetPads)(int*);
typedef void* (*SdlOpen)(unsigned);
typedef int (*SdlConnected)(void*);
typedef void (*SdlUpdate)(void);
typedef int (*SdlButton)(void*, int);
typedef short (*SdlAxis)(void*, int);
typedef void (*SdlFree)(void*);
typedef void (*SdlClose)(void*);
typedef const char* (*SdlName)(void*);
typedef int (*SdlHint)(const char*, const char*);
typedef int (*SdlType)(void*);
static struct { SdlInit init; SdlGetPads pads; SdlOpen open; SdlConnected conn; SdlUpdate update; SdlButton btn; SdlAxis axis;
  SdlFree free; SdlClose close; SdlName name; SdlHint hint; SdlType type; void* pad[WIN_PAD_PLAYERS]; unsigned id[WIN_PAD_PLAYERS];
  u64 next_scan; int ok; } sdl;

static void sdl_load(void){
  HMODULE h=LoadLibraryA("SDL3.dll"); if(!h){ LOG("pads: no SDL3.dll, XInput pads only (PlayStation pads need SDL3.dll)\n"); return; }
#define SDLF(f,t,n) sdl.f=(t)GetProcAddress(h,n)
  SDLF(init,SdlInit,"SDL_Init"); SDLF(pads,SdlGetPads,"SDL_GetGamepads"); SDLF(open,SdlOpen,"SDL_OpenGamepad");
  SDLF(conn,SdlConnected,"SDL_GamepadConnected"); SDLF(update,SdlUpdate,"SDL_UpdateGamepads"); SDLF(btn,SdlButton,"SDL_GetGamepadButton");
  SDLF(axis,SdlAxis,"SDL_GetGamepadAxis"); SDLF(free,SdlFree,"SDL_free"); SDLF(close,SdlClose,"SDL_CloseGamepad"); SDLF(name,SdlName,"SDL_GetGamepadName");
  SDLF(hint,SdlHint,"SDL_SetHint"); SDLF(type,SdlType,"SDL_GetGamepadType");
#undef SDLF
  if(!sdl.init||!sdl.pads||!sdl.open||!sdl.update||!sdl.btn||!sdl.axis){ LOG("pads: SDL3.dll is not SDL 3, ignored\n"); return; }
  if(sdl.hint){ sdl.hint("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS","1"); sdl.hint("SDL_JOYSTICK_HIDAPI_PS5_RUMBLE","0"); }
  if(!sdl.init(0x00002000u /* SDL_INIT_GAMEPAD */)){ LOG("pads: SDL_Init failed, XInput pads only\n"); return; }
  sdl.ok=1; LOG("pads: SDL3 on (PlayStation, Xbox, Switch Pro and other pads)\n"); }

/* local multiplayer, after upstream's pad_win32.c (from mkw-recomp, MIT, see NOTICE.txt): a new SDL pad takes the
   first free slot, in connection order, and keeps it while connected. slot i is player i+1 (multi_controller=1) */
static void sdl_pump(void){
  if(!sdl.ok) return;
  sdl.update();
  for(int i=0;i<WIN_PAD_PLAYERS;i++) if(sdl.pad[i] && sdl.conn && !sdl.conn(sdl.pad[i])){
    if(sdl.close) sdl.close(sdl.pad[i]); sdl.pad[i]=NULL; LOG("pads: player %d's controller disconnected\n",i+1); }
  u64 now=plat_ns(); if(now<sdl.next_scan) return; sdl.next_scan=now+1000000000ull;
  int n=0; unsigned* ids=sdl.pads(&n);
  for(int k=0;ids && k<n;k++){ int open=0, slot=-1;
    for(int i=0;i<WIN_PAD_PLAYERS;i++){ if(sdl.pad[i] && sdl.id[i]==ids[k]) open=1; if(!sdl.pad[i] && slot<0) slot=i; }
    if(open || slot<0) continue;
    if(!(sdl.pad[slot]=sdl.open(ids[k]))) continue;
    sdl.id[slot]=ids[k]; LOG("pads: %s: player %d\n",sdl.name? sdl.name(sdl.pad[slot]) : "connected",slot+1); }
  if(ids && sdl.free) sdl.free(ids); }

/* fills an XInput state from SDL slot i, 0 = no pad there */
static int sdl_read(int i, XST* s){
  void* p= sdl.ok? sdl.pad[i] : NULL; if(!p) return 0;
  WORD x=0;
  /* SDL buttons: 0 south 1 east 2 west 3 north 4 back 5 guide 6 start 7 lstick 8 rstick 9 lshoulder 10 rshoulder
     11 up 12 down 13 left 14 right. on a PlayStation pad south = cross, east = circle, west = square, north = triangle */
  static const WORD map[15]={0x1000,0x2000,0x4000,0x8000,0x0020,0,0x0010,0x0040,0x0080,0x0100,0x0200,0x0001,0x0002,0x0004,0x0008};
  for(int b=0;b<15;b++) if(map[b] && sdl.btn(p,b)) x|=map[b];
  memset(s,0,sizeof *s); XGP* g=&s->Gamepad; g->wButtons=x;
  short ly=sdl.axis(p,1), ry=sdl.axis(p,3);
  g->sThumbLX=sdl.axis(p,0); g->sThumbLY= ly==-32768? 32767 : -ly; g->sThumbRX=sdl.axis(p,2); g->sThumbRY= ry==-32768? 32767 : -ry;
  g->bLeftTrigger=(BYTE)(sdl.axis(p,4)>>7); g->bRightTrigger=(BYTE)(sdl.axis(p,5)>>7);
  return 1; }

/* in-game menu (menu.cpp) */
extern int menu_is_open(void); extern void menu_key(int,int); extern void menu_char(unsigned); extern void menu_mouse_pos(int,int);
extern void menu_mouse_button(int,int); extern void menu_wheel(float); extern void menu_pad(unsigned,int); extern void menu_draw_gl(void);
#define UI_BLOCK (menu_is_open())

static void set_fullscreen(int on){
  DWORD st=GetWindowLong(g_hwnd,GWL_STYLE);
  if(on && !g_fullscreen){
    MONITORINFO mi={sizeof mi};
    if(GetWindowPlacement(g_hwnd,&g_wp) && GetMonitorInfo(MonitorFromWindow(g_hwnd,MONITOR_DEFAULTTOPRIMARY),&mi)){
      SetWindowLong(g_hwnd,GWL_STYLE,st&~WS_OVERLAPPEDWINDOW);
      SetWindowPos(g_hwnd,HWND_TOP,mi.rcMonitor.left,mi.rcMonitor.top,mi.rcMonitor.right-mi.rcMonitor.left,mi.rcMonitor.bottom-mi.rcMonitor.top,SWP_NOOWNERZORDER|SWP_FRAMECHANGED); }
    g_fullscreen=1;
  } else if(!on && g_fullscreen){
    SetWindowLong(g_hwnd,GWL_STYLE,st|WS_OVERLAPPEDWINDOW); SetWindowPlacement(g_hwnd,&g_wp);
    SetWindowPos(g_hwnd,NULL,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOOWNERZORDER|SWP_FRAMECHANGED);
    g_fullscreen=0; }
}

/* optional: launch the lossless scaling app next to the game (lossless_scaling=1). this path doesn't touch its
   dll, the app just captures our window */
static int file_exists_(const char* p){ DWORD a=GetFileAttributesA(p); return a!=INVALID_FILE_ATTRIBUTES && !(a&FILE_ATTRIBUTE_DIRECTORY); }

static int ls_find(char* out){
  if(g_ls_path[0] && file_exists_(g_ls_path)){ strcpy(out,g_ls_path); return 1; }
  static char libs[10][600]; int nl=0;
  typedef LONG (WINAPI*RGV)(HKEY,LPCSTR,LPCSTR,DWORD,LPDWORD,PVOID,LPDWORD);
  HMODULE a=LoadLibraryA("advapi32.dll"); RGV rgv= a? (RGV)GetProcAddress(a,"RegGetValueA") : NULL;
  char sp[600]; DWORD sz=sizeof sp;
  if(rgv && rgv(HKEY_CURRENT_USER,"Software\\Valve\\Steam","SteamPath",0x0000ffff,NULL,sp,&sz)==0 && sp[0]){ strncpy(libs[nl],sp,599); libs[nl][599]=0; nl++; }
  strcpy(libs[nl++],"C:\\Program Files (x86)\\Steam"); strcpy(libs[nl++],"C:\\Program Files\\Steam");
  { char vdf[700]; snprintf(vdf,sizeof vdf,"%s\\steamapps\\libraryfolders.vdf",libs[0]); FILE* f=fopen(vdf,"r");
    if(f){ char ln[800]; while(fgets(ln,sizeof ln,f) && nl<10){ char* p=strstr(ln,"\"path\""); if(!p) continue; p=strchr(p+6,'"'); if(!p) continue; p++; char* e=strchr(p,'"'); if(!e) continue; *e=0;
        int k=0; for(char* q=p;*q && k<599;q++){ if(q[0]=='\\' && q[1]=='\\') q++; libs[nl][k++]=*q; } libs[nl][k]=0; nl++; }
      fclose(f); } }
  for(int i=0;i<nl;i++){ char c[800]; snprintf(c,sizeof c,"%s\\steamapps\\common\\Lossless Scaling\\LosslessScaling.exe",libs[i]); for(char* q=c;*q;q++) if(*q=='/') *q='\\';
    if(file_exists_(c)){ strcpy(out,c); return 1; } }
  return 0; }

static void ls_launch(void){
  if(!g_ls_mode) return;
  if(FindWindowA(NULL,"Lossless Scaling")){ LOG("lossless scaling: already running\n"); return; }
  char p[1024]; if(!ls_find(p)){ LOG("lossless scaling: not found (install it from Steam, or set lossless_path=C:\\...\\LosslessScaling.exe in the .ini)\n"); return; }
  char dir[1024]; strcpy(dir,p); char* sl=strrchr(dir,'\\'); if(sl) *sl=0;
  STARTUPINFOA si; memset(&si,0,sizeof si); si.cb=sizeof si; si.dwFlags=STARTF_USESHOWWINDOW; si.wShowWindow=SW_SHOWMINNOACTIVE; PROCESS_INFORMATION pi;
  if(CreateProcessA(p,NULL,NULL,NULL,FALSE,0,NULL,dir,&si,&pi)){ CloseHandle(pi.hThread); CloseHandle(pi.hProcess); LOG("lossless scaling: started (%s)\n",p); }
  else LOG("lossless scaling: could not open %s (error %lu)\n",p,(unsigned long)GetLastError());
  SetForegroundWindow(g_hwnd); }

/* window title update for lsfg on/off, posted from the GPU thread */
static char g_title[256];

static void set_game_title(HWND h, const char* status){
  char speed[32]="", title[416];
  if(swr_speed_available()) snprintf(speed,sizeof speed,"  |  Speed: %dx",swr_speed());
  snprintf(title,sizeof title,"%s%s%s%s",g_title,speed,status? "  |  " : "",status? status : "");
  SetWindowTextA(h,title);
}

void backend_lsfg_state(int on, int mult){ if(g_hwnd) PostMessageA(g_hwnd,WM_APP+7,(WPARAM)on,(LPARAM)mult); }

/* F6 recording state in the title bar */
volatile int g_rec_toggle;

void backend_rec_state(int on){ if(g_hwnd) PostMessageA(g_hwnd,WM_APP+8,(WPARAM)on,0); }

/* keys -> HidNpadButton bits, from the [Keyboard] keys of the .ini (main.c) */
static u64 keymap(WPARAM k){ extern unsigned long long keybind_bits(int vk); return keybind_bits((int)k); }

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l){
  switch(m){
  case WM_CLOSE: LOG("window: closed by the user or the system\n"); g_quit=1; return 0;
  case WM_QUERYENDSESSION: LOG("window: Windows is logging off / shutting down\n"); break;
  case WM_POWERBROADCAST: if(w==PBT_APMSUSPEND) LOG("window: the PC is going to sleep\n"); else if(w==PBT_APMRESUMEAUTOMATIC) LOG("window: the PC resumed from sleep\n"); break;
  case WM_MOVE: mouse_capture(); break;
  case WM_SETFOCUS: mouse_capture(); return 0;
  case WM_SIZE: mouse_capture(); g_ww=LOWORD(l); g_wh=HIWORD(l); if(g_ww<1) g_ww=1; if(g_wh<1) g_wh=1; { extern void nvn_window_resized(int,int); nvn_window_resized(g_ww,g_wh); } return 0;
  case WM_SYSKEYDOWN: if(w==VK_RETURN){ if(!(l&(1<<30))) set_fullscreen(!g_fullscreen); return 0; } if(w==VK_F4) break; /* let Alt+F4 through */
  /* fallthrough */
  case WM_KEYDOWN:
    /* a held key auto repeats (bit 30), the one shot actions below only fire on the first press or holding F6
       would start and stop the recording every frame */
    /* Esc opens and closes the in-game menu (menu.cpp); quitting is a button there. while the menu is open it gets
       the keys and the game gets none */
    /* SetCursorPos on the spot sends WM_SETCURSOR now, so the arrow shows (or hides) without waiting for the mouse to move */
    if(w==VK_ESCAPE){ if(!(l&(1<<30))){ menu_key(VK_ESCAPE,1); keys_held=0; mouse_capture(); POINT p; if(GetCursorPos(&p)) SetCursorPos(p.x,p.y); } return 0; }
    if(menu_is_open()){ menu_key((int)w,1); return 0; }
    { int a=hotkey_action((int)w); if(a>=0){   /* the shortcut keys (Esc menu > Controls > Shortcuts); F1 does nothing */
      if(l&(1<<30)) return 0;
      switch(a){
        case HK_FULLSCREEN: set_fullscreen(!g_fullscreen); break;
        case HK_SHOT: g_shot_req=1; break;
        case HK_RECORD: g_rec_toggle=1; break;
        case HK_FF: if(swr_speed_cycle()) set_game_title(h,NULL); break;
        case HK_NORMAL: if(swr_speed_normal()) set_game_title(h,NULL); break;
        case HK_CAPTURE: { extern volatile int g_png_capture_req; g_png_capture_req=1; break; }
        case HK_TRACE: { extern void gpu_gl_dump_rts(void); extern void kernel_dump_threads(void); extern __thread FILE* g_log_redirect;
          CreateDirectoryA("captures",NULL); FILE* f=fopen("captures/threads.txt","w");   /* written next to the trace */
          if(f){ g_log_redirect=f; kernel_dump_threads(); g_log_redirect=NULL; fclose(f); }
          kernel_dump_threads(); gpu_gl_dump_rts(); break; }
        case HK_JOYCON: set_game_title(h,hotkey_joycon_toggle()); break;
        case HK_FPS: set_game_title(h,hotkey_fps_toggle()); break; }
      return 0; } }
    keys_held|=keymap(w); return 0;
  case WM_SYSKEYUP: case WM_KEYUP: if(w==VK_ESCAPE) return 0; if(menu_is_open()) menu_key((int)w,0); keys_held&=~keymap(w); return 0;
  case WM_CHAR: if(menu_is_open() && w>=32) menu_char((unsigned)w); return 0;
  case WM_MOUSEMOVE: if(menu_is_open()) menu_mouse_pos((short)LOWORD(l),(short)HIWORD(l)); break;
  case WM_LBUTTONDOWN: case WM_LBUTTONUP: if(menu_is_open()){ menu_mouse_pos((short)LOWORD(l),(short)HIWORD(l)); menu_mouse_button(0,m==WM_LBUTTONDOWN); return 0; } break;
  case WM_RBUTTONDOWN: case WM_RBUTTONUP: if(menu_is_open()){ menu_mouse_button(1,m==WM_RBUTTONDOWN); return 0; } break;
  case WM_MOUSEWHEEL: if(menu_is_open()){ menu_wheel((short)HIWORD(w)/120.0f); return 0; } break;
  case WM_APP+20: set_fullscreen((int)w); return 0;   /* the menu's fullscreen box */
  /* the menu opened or closed (Esc, the pad, its Resume row, B): clip or free the mouse, and SetCursorPos on the spot
     sends WM_SETCURSOR now, so the arrow shows (or hides) without waiting for the mouse to move */
  case WM_APP+21: mouse_capture(); if(!g_background){ POINT p; if(GetCursorPos(&p)) SetCursorPos(p.x,p.y); } return 0;
  case WM_KILLFOCUS: keys_held=0; ClipCursor(NULL); InterlockedExchange(&g_mouse_dx,0); InterlockedExchange(&g_mouse_dy,0); return 0;
  case WM_INPUT: {
    RAWINPUT raw; UINT size=sizeof raw;
    if(g_mouse_mode && GetForegroundWindow()==h && GetRawInputData((HRAWINPUT)l,RID_INPUT,&raw,&size,sizeof(RAWINPUTHEADER))==sizeof raw && raw.header.dwType==RIM_TYPEMOUSE && !(raw.data.mouse.usFlags&MOUSE_MOVE_ABSOLUTE)){
      InterlockedExchangeAdd(&g_mouse_dx,raw.data.mouse.lLastX); InterlockedExchangeAdd(&g_mouse_dy,raw.data.mouse.lLastY);
    }break;
  }
  case WM_APP+8: set_game_title(h,w? "RECORDING (F6 to stop)" : "Video saved in the recordings folder"); return 0;
  case WM_APP+7: { char t[64]; if(w) snprintf(t,sizeof t,"LSFG ON x%d (frame generation)",(int)l); else snprintf(t,sizeof t,"LSFG standby"); set_game_title(h,t); return 0; }
  case WM_SETCURSOR: if(menu_is_open()){ if(LOWORD(l)==HTCLIENT){ SetCursor(LoadCursor(NULL,IDC_ARROW)); return TRUE; } break; }
    if((g_fullscreen || (g_mouse_mode && GetForegroundWindow()==h)) && LOWORD(l)==HTCLIENT){ SetCursor(NULL); return TRUE; } break;
  }
  return DefWindowProcA(h,m,w,l);
}

static char g_title[256];

/* window + message pump on their own thread so nothing stalls them */
static void win_thread(void* arg){ (void)arg;
  HINSTANCE hi=GetModuleHandle(NULL);
  WNDCLASSA wc={0}; wc.style=CS_OWNDC; wc.lpfnWndProc=wndproc; wc.hInstance=hi; wc.hCursor=LoadCursor(NULL,IDC_ARROW);
  wc.hIcon=LoadIcon(hi,MAKEINTRESOURCE(1)); if(!wc.hIcon) wc.hIcon=LoadIcon(NULL,IDI_APPLICATION);
  wc.hbrBackground=(HBRUSH)GetStockObject(BLACK_BRUSH); wc.lpszClassName="SwitchRecompWnd";
  RegisterClassA(&wc);
  RECT r={0,0,1280,720}; AdjustWindowRect(&r,WS_OVERLAPPEDWINDOW,FALSE);
  if(g_background){
    /* SWR_BACKGROUND=1 (automated tests): a shown window placed past the right edge of all monitors, never
       activated, no taskbar or Alt+Tab entry. it still renders and takes posted keys, and F7 captures read the
       game's own image, so tests work while someone uses the PC */
    int x=GetSystemMetrics(SM_XVIRTUALSCREEN)+GetSystemMetrics(SM_CXVIRTUALSCREEN)+200, y=GetSystemMetrics(SM_YVIRTUALSCREEN);
    int w=r.right-r.left, h=r.bottom-r.top;
    /* SWR_SHOW_AT=x,y[,w,h]: same background mode, but visible at that spot (e.g. a second monitor) so a test can be watched */
    const char* at=getenv("SWR_SHOW_AT"); int shown= at && sscanf(at,"%d,%d,%d,%d",&x,&y,&w,&h)>=2;
    g_hwnd=CreateWindowExA(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,"SwitchRecompWnd",g_title,WS_OVERLAPPEDWINDOW,x,y,w,h,NULL,NULL,hi,NULL);
    ShowWindow(g_hwnd,SW_SHOWNOACTIVATE); ShowWindow(g_hwnd,SW_SHOWNOACTIVATE);   /* the first call can be swallowed by the launcher's show mode */
    SetWindowPos(g_hwnd,shown? HWND_TOP : HWND_BOTTOM,x,y,w,h,SWP_NOACTIVATE);
    LOG("window: background mode (%s at %d,%d, no focus, no sound, pad and keyboard ignored)\n",shown?"shown":"off-screen",x,y); }
  else g_hwnd=CreateWindowA("SwitchRecompWnd",g_title,WS_OVERLAPPEDWINDOW|WS_VISIBLE,CW_USEDEFAULT,CW_USEDEFAULT,r.right-r.left,r.bottom-r.top,NULL,NULL,hi,NULL);
  set_game_title(g_hwnd,NULL);
  RAWINPUTDEVICE rid={1,2,0,g_hwnd}; RegisterRawInputDevices(&rid,1,sizeof rid);
  g_hdc=GetDC(g_hwnd);
  PIXELFORMATDESCRIPTOR pfd={sizeof pfd,1,PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,PFD_TYPE_RGBA,32};
  pfd.cDepthBits=24; pfd.cStencilBits=8; pfd.iLayerType=PFD_MAIN_PLANE;
  SetPixelFormat(g_hdc,ChoosePixelFormat(g_hdc,&pfd),&pfd);
  if(!g_background){ if(g_want_fs) set_fullscreen(1); ls_launch(); mouse_capture(); }
  SetEvent(g_ready);
  MSG msg; while(GetMessageA(&msg,NULL,0,0)>0){ TranslateMessage(&msg); DispatchMessageA(&msg); }
  g_quit=1;
}

void video_init(const char* title){
  snprintf(g_title,sizeof g_title,"%s - SwitchRecomp",title);
  { const char* e=getenv("SWR_BACKGROUND"); g_background= e && *e=='1'; }
  xinput_load();
  timeBeginPeriod(1);
  g_ready=CreateEventA(NULL,TRUE,FALSE,NULL);
  _beginthread(win_thread,1<<20,NULL);
  WaitForSingleObject(g_ready,INFINITE);
  g_start=plat_ns(); if(getenv("SWR_REC")) g_rec_toggle=1;
  { /* under proton the driver is mesa, glthread has to be turned on from the steam launch options */
    HMODULE nt=GetModuleHandleA("ntdll.dll"); if(nt && GetProcAddress(nt,"wine_get_version"))
      LOG("Proton/Wine detected: for more FPS put   mesa_glthread=true %%command%%   in the game's Steam launch options (moves the OpenGL driver work to another core)\n"); }
  { extern int g_gpu_nvn; extern void nvn_window_set(void*); if(g_gpu_nvn){ nvn_window_set(g_hwnd); return; } }   /* renderer=vulkan: the NVN layer draws on this window, no OpenGL */
  extern void gpu_gl_start(void); gpu_gl_start();
}

/* ---------------------------------------------------------------- GL, GPU thread */
typedef HGLRC (WINAPI *CCA)(HDC,HGLRC,const int*);
typedef BOOL (WINAPI *SWI)(int);

static int create_gl(int offline){
  HGLRC tmp=wglCreateContext(g_hdc); if(!tmp) return 0;
  wglMakeCurrent(g_hdc,tmp);
  CCA cca=(CCA)wglGetProcAddress("wglCreateContextAttribsARB");
  static const int vers[4][2]={{4,6},{4,5},{4,4},{4,3}};
  for(int i=0;i<4 && !g_ctx && cca;i++){ int ca[]={0x2091,vers[i][0],0x2092,vers[i][1],0x9126,0x00000001,0}; g_ctx=cca(g_hdc,NULL,ca);
    if(g_ctx && !offline){ /* shared contexts for the shader compile threads: three, up to nine on NVIDIA, where extra threads feed helper processes */
      typedef const unsigned char* (WINAPI *GS)(unsigned); GS gs=(GS)GetProcAddress(GetModuleHandleA("opengl32.dll"),"glGetString");
      const char* vn= gs? (const char*)gs(0x1F00) : NULL; int nw= vn && strstr(vn,"NVIDIA")? 10 : 3;
      for(int k=0;k<nw;k++) g_wctx[k]=cca(g_hdc,g_ctx,ca); } }
  wglMakeCurrent(NULL,NULL); wglDeleteContext(tmp);
  if(!g_ctx){ if(!offline) fatal("Your graphics card does not support OpenGL 4.3.\nPlease update your GPU driver."); return 0; }
  if(!wglMakeCurrent(g_hdc,g_ctx)) return 0;
  if(offline) return 1;
  SWI si=(SWI)wglGetProcAddress("wglSwapIntervalEXT"); extern int g_opt_vsync; if(si) si(g_opt_vsync?1:0);
  return 1; }

int backend_gl_create(void){ return create_gl(0); }

/* Private short-lived process: no game window, input, sound, hooks or worker threads. */
int backend_compile_context(void){
  WNDCLASSA wc={0}; wc.style=CS_OWNDC; wc.lpfnWndProc=DefWindowProcA;
  wc.hInstance=GetModuleHandleA(NULL); wc.lpszClassName="SWRShaderPreparation";
  if(!RegisterClassA(&wc)) return 0;
  HWND window=CreateWindowA(wc.lpszClassName,"",WS_POPUP,0,0,1,1,NULL,NULL,wc.hInstance,NULL);
  if(!window || !(g_hdc=GetDC(window))) return 0;
  PIXELFORMATDESCRIPTOR pfd={sizeof pfd,1,PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,PFD_TYPE_RGBA,32};
  pfd.cDepthBits=24; pfd.cStencilBits=8; pfd.iLayerType=PFD_MAIN_PLANE;
  int pf=ChoosePixelFormat(g_hdc,&pfd);
  return pf && SetPixelFormat(g_hdc,pf,&pfd) && create_gl(1);
}

void* backend_gl_proc(const char* n){
  void* p=(void*)wglGetProcAddress(n);
  if(!p || p==(void*)1 || p==(void*)2 || p==(void*)3 || p==(void*)-1){ static HMODULE gl; if(!gl) gl=LoadLibraryA("opengl32.dll"); p=(void*)GetProcAddress(gl,n); }
  return p; }

void backend_gl_swap(void){ menu_draw_gl(); SwapBuffers(g_hdc); }

/* for the in-game menu */
void backend_request_fullscreen(int on){ PostMessageA(g_hwnd,WM_APP+20,(WPARAM)(on!=0),0); }
int backend_is_fullscreen(void){ return g_fullscreen; }
void backend_request_quit(void){ LOG("window: quit from the menu\n"); g_quit=1; }

/* each compile thread takes the next shared context */
int backend_gl_worker_current(void){ int k=__atomic_fetch_add(&g_wnext,1,__ATOMIC_ACQ_REL); return k<10 && g_wctx[k] && wglMakeCurrent(g_hdc,g_wctx[k]); }

void backend_window_size(int* w, int* h){ *w=g_ww; *h=g_wh; }

void video_present_rgba(const u32* px, int w, int h, int stride){ extern void gpu_gl_present_cpu(const u32*,int,int,int); gpu_gl_present_cpu(px,w,h,stride); }

static i32 axis(u64 b, int neg, int pos){ return ((b>>pos)&1? 32767:0) - ((b>>neg)&1? 32767:0); }

static i32 dz(i32 v){ return (v>-7000 && v<7000)? 0 : v; }

/* XInput buttons plus LT/RT as 0x10000/0x20000: the controller buttons padbind_bits (main.c) knows */
extern unsigned long long padbind_bits(unsigned phys);
static unsigned pad_phys(const XGP* g){ return g->wButtons | (g->bLeftTrigger>60? 0x10000u : 0) | (g->bRightTrigger>60? 0x20000u : 0); }
/* SDL_GamepadType -> the menu's button pictures: 1 Xbox, 2 PlayStation 4 (and 3), 3 PlayStation 5, 4 Switch Pro / Joy-Cons */
static int sdl_kind(int t){ return t==4 || t==5? 2 : t==6? 3 : t>=7 && t<=10? 4 : 1; }
static volatile int g_pad_kind;
int backend_pad_kind(void){ return g_pad_kind; }

void video_poll(void){
  static int sdl_tried; if(!sdl_tried){ sdl_tried=1; sdl_load(); }
  int focused=GetForegroundWindow()==g_hwnd && !UI_BLOCK;
  /* the pad also drives the menu: View+Menu (Share+Options on PlayStation) opens it */
  if(!g_background) sdl_pump();
  /* the menu follows the lowest player with a controller */
  { XST ms; int got=0, slot=-1; if(GetForegroundWindow()==g_hwnd && !g_background){ for(int i=0;i<WIN_PAD_PLAYERS && !got;i++) if((got=sdl_read(i,&ms))) slot=i; if(!got && xget) for(DWORD i=0;i<4 && !got;i++) got=!xget(i,&ms); }
    /* for the menu: the buttons, LT/RT as 0x10000/0x20000 (a controller button can be bound to them), and the left
       stick's directions as 0x40000.. (it moves through the menu like the d-pad) */
    unsigned mb=got? pad_phys(&ms.Gamepad) : 0;
    if(got){ if(ms.Gamepad.sThumbLY>16000) mb|=0x40000; if(ms.Gamepad.sThumbLY<-16000) mb|=0x80000; if(ms.Gamepad.sThumbLX<-16000) mb|=0x100000; if(ms.Gamepad.sThumbLX>16000) mb|=0x200000; }
    /* which controller, for the button pictures in the menu: SDL's type, or Xbox for an XInput pad */
    g_pad_kind= !got? 0 : slot>=0 && sdl.type? sdl_kind(sdl.type(sdl.pad[slot])) : 1;
    menu_pad(mb, got);
    static int menu_was; if(menu_is_open()!=menu_was){ menu_was=!menu_was; PostMessageA(g_hwnd,WM_APP+21,0,0); }
    if(menu_is_open()) focused=0; }
  /* SWR_INPUT_UNFOCUSED=1 (automated tests): keys posted to the window count even when it isn't in front, since
     Windows won't let a background script bring it forward while someone uses another window */
  static int unfocused_input=-1; if(unfocused_input<0){ const char* e=getenv("SWR_INPUT_UNFOCUSED"); unfocused_input= (e && *e=='1') || g_background; }
  if(g_background) focused=0;   /* the real pad and mouse belong to whoever is using the PC; only posted keys count */
  u64 k=(focused || (unfocused_input && !UI_BLOCK))?keys_held:0, b=k&0xFFFFull;
  i32 lx=axis(k,40,42), ly=axis(k,43,41), rx=axis(k,44,46), ry=axis(k,47,45);
  if(g_mouse_mode){
    u64 now=plat_ns(); u64 elapsed=now-g_mouse_time;
    if(!focused){ g_mouse_rx=g_mouse_ry=0; g_mouse_time=now; }
    else if(elapsed>=8000000ull){
      LONG dx=InterlockedExchange(&g_mouse_dx,0),dy=InterlockedExchange(&g_mouse_dy,0);
      double sensitivity=5.0*pow(250.0,(g_mouse_sensitivity-10)/490.0);   /* 10% = 5x, 100% ~ 14x, 500% = 1250x */
      double scale=32767.0*500000.0*sensitivity/(double)elapsed;
      double x=dx*scale,y=-dy*scale;
      g_mouse_rx=(i32)(x>32767?32767:x< -32767?-32767:x);
      g_mouse_ry=(i32)(y>32767?32767:y< -32767?-32767:y); g_mouse_time=now;
    }
    rx=(g_mouse_invert&1)?-g_mouse_rx:g_mouse_rx; ry=(g_mouse_invert&2)?-g_mouse_ry:g_mouse_ry;
  }
  __atomic_store_n(&g_pad_icons_xbox,!g_pad_by_position,__ATOMIC_RELAXED);   /* the on-screen button diamonds follow the mapping (gpu_gl.c) */
  /* one controller per player (multi_controller=1): SDL slot i, or without SDL pads XInput user i, is player i+1.
     multi_controller=0: the first controller found is player 1. each Switch button reads the controller button set in
     [Controller] (main.c: padbind_bits). by default A = A (confirm), B = B, X = X, Y = Y; pad_buttons=1 makes the
     default Switch positions: A right (xbox B), B bottom */
  PadState pads[WIN_PAD_PLAYERS]; memset(pads,0,sizeof pads);
  u32 players=0;
  if(focused){ XST s; int any_sdl=0;
    for(int i=0;i<WIN_PAD_PLAYERS;i++){ if(!sdl_read(i,&s)) continue; any_sdl=1;
      int p=g_pad_multi? i : 0; XGP* g=&s.Gamepad; PadState* o=&pads[p];
      o->buttons=padbind_bits(pad_phys(g)); o->lx=g->sThumbLX; o->ly=g->sThumbLY; o->rx=g->sThumbRX; o->ry=g->sThumbRY;
      players|=1u<<p; if(!g_pad_multi) break; }
    if(!any_sdl && xget) for(DWORD i=0;i<4;i++){ if(xget(i,&s)) continue;
      int p=g_pad_multi? (int)i : 0; XGP* g=&s.Gamepad; PadState* o=&pads[p];
      o->buttons=padbind_bits(pad_phys(g)); o->lx=g->sThumbLX; o->ly=g->sThumbLY; o->rx=g->sThumbRX; o->ry=g->sThumbRY;
      players|=1u<<p; if(!g_pad_multi) break; }
  }
  { /* out of focus (or with the Esc menu open) the controllers stay connected, so players keep their places, and press nothing */
    static u32 last; if(focused) last=players; else players=last; }
  { /* SWR_VIRTUAL_PADS=N (tests): players 2..N+1 have a controller that presses nothing, also in background mode */
    static int virt=-1; if(virt<0){ const char* e=getenv("SWR_VIRTUAL_PADS"); virt= e? atoi(e) : 0; if(virt>WIN_PAD_PLAYERS-1) virt=WIN_PAD_PLAYERS-1; if(virt<0) virt=0; }
    for(int p=1;p<=virt;p++) players|=1u<<p; }
  if(players&1 && focused){
    b|=pads[0].buttons;
    if(!lx&&!ly){ lx=dz(pads[0].lx); ly=dz(pads[0].ly); }
    if(!rx&&!ry){ rx=dz(pads[0].rx); ry=dz(pads[0].ry); }
  }
  for(int p=1;p<WIN_PAD_PLAYERS;p++){
    PadState* o=&g_pad_player[p]; memset(o,0,sizeof *o);
    if(!(players>>p&1) || !focused) continue;
    o->buttons=pads[p].buttons; o->lx=dz(pads[p].lx); o->ly=dz(pads[p].ly); o->rx=dz(pads[p].rx); o->ry=dz(pads[p].ry);
  }
  { static u32 said=1; u32 now_players=players|1u; if(now_players!=said){ said=now_players; LOG("input: players with a controller %x\n",now_players); } }
  __atomic_store_n(&g_pad_players,players|1u,__ATOMIC_RELAXED);
  /* stick-as-button bits 16..23 */
  if(lx<-16000) b|=1ull<<16; if(ly>16000) b|=1ull<<17; if(lx>16000) b|=1ull<<18; if(ly<-16000) b|=1ull<<19;
  if(rx<-16000) b|=1ull<<20; if(ry>16000) b|=1ull<<21; if(rx>16000) b|=1ull<<22; if(ry<-16000) b|=1ull<<23;
  if(g_script[0]){ /* test input like the X11 backend: "ms:hex,ms:hex,..." holds those buttons for 300 ms */
    u64 el=(plat_ns()-g_start)/1000000ull; const char* p=g_script;
    while(*p){ u64 t=strtoull(p,(char**)&p,10); if(*p!=':') break; p++; u64 m=strtoull(p,(char**)&p,16); if(el>=t && el<t+300) b|=m; if(*p==',') p++; } }
  g_pad.buttons=b; g_pad.lx=lx; g_pad.ly=ly; g_pad.rx=rx; g_pad.ry=ry;
}

extern volatile u64 g_trace_at_ns;   /* SWR_TRACE_ON_FILE (svc_fs.c): when to take an F5 trace */
void frontend_frame(void){
  if(g_trace_at_ns && plat_ns()>=g_trace_at_ns){ g_trace_at_ns=0; extern void gpu_gl_dump_rts(void); gpu_gl_dump_rts(); }
  extern u64 gpu_gl_screenshot(const char* path);
  if(g_shot_req){ g_shot_req=0; char p[MAX_PATH]; SYSTEMTIME t; GetLocalTime(&t); CreateDirectoryA("captures",NULL);
    snprintf(p,sizeof p,"captures/screenshot_%04d%02d%02d_%02d%02d%02d",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond); gpu_gl_screenshot(p); }
  if(g_seconds && plat_ns()-g_start>=(u64)g_seconds*1000000000ull){
    u64 h=gpu_gl_screenshot(g_shot[0]? g_shot : NULL); fprintf(stderr,"\nframes=%d hash=%016llx\n",g_frames,(unsigned long long)h);
    extern void save_hints(void); save_hints(); { extern void gpu_gl_rec_finish(void); extern void gpu_gl_cache_finish(void); gpu_gl_rec_finish(); gpu_gl_cache_finish(); } fflush(NULL); ExitProcess(0); }
}

int backend_glq_ok(void){ return 1; }   /* GL calls go through glq */
