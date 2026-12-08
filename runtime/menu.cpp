/* OpenJamboree in-game menu: Esc (or View+Menu on a pad) opens it over the game.
   Dear ImGui (MIT, runtime/imgui) drawn with its OpenGL 3 backend on the GL thread, right before SwapBuffers
   (backend_win32.c and backend_x11.c: backend_gl_swap). The window thread and the game thread only push input events into a small
   locked queue; everything ImGui runs on the GL thread. Settings go through ini_set_apply (main.c), the same path as
   editing the .ini, so the menu and the file always agree.
   While the menu is open the game gets no keyboard, mouse or pad input (backend_win32.c: UI_BLOCK).
   Navigation is the menu's own, not ImGui's: every setting is a row, up/down picks a row, left/right changes its value,
   A/Enter activates it, LB/RB (Q/E) switch tabs and B/Esc closes, like a console settings screen. The mouse works too. */
#include "imgui/imgui.h"
#include "imgui/imgui_impl_opengl3.h"
#include "imgui/imgui_internal.h"   /* ClearActiveID, ClosePopupToLevel */
#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
typedef long LONG;
/* the window threads pass Windows key codes; backend_x11.c turns X11 keys into these */
enum { VK_BACK = 0x08, VK_TAB = 0x09, VK_RETURN = 0x0D, VK_SHIFT = 0x10, VK_CONTROL = 0x11, VK_MENU = 0x12, VK_ESCAPE = 0x1B,
       VK_SPACE = 0x20, VK_PRIOR = 0x21, VK_NEXT = 0x22, VK_END = 0x23, VK_HOME = 0x24, VK_LEFT = 0x25, VK_UP = 0x26,
       VK_RIGHT = 0x27, VK_DOWN = 0x28, VK_DELETE = 0x2E };
#endif
#include <GL/gl.h>
#include <chrono>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef APIENTRY
#define APIENTRY
#endif

extern "C" {
const char* ini_value(const char* k, const char* def);
void ini_set_apply(const char* k, const char* v);
void backend_window_size(int* w, int* h);
void backend_request_fullscreen(int on);
int backend_is_fullscreen(void);
void backend_request_quit(void);
int lan_menu_ifaces(char labels[][128], char ips[][20], int max);
const char* lan_if_name(void);
const char* lan_if_kind_name(void);
int lan_if_nobc(void);
int lan_lobby_list(char nick[][32], char ip[][20], int* host, unsigned short* port, int max);
void online_server_start(void);
int online_on(void);
unsigned lan_ip(void);
void* backend_gl_proc(const char* n);
int plat_mkdir(const char* path);
void lan_firewall_check(void);
void lan_firewall_fix(void);
int lan_firewall_state(void);
void lan_reach_check(void);
int lan_auto_hosting(void);
int lan_off_host_net(void);
int lan_reach_state(char* ip, unsigned short* port);
int keybind_count(void);
const char* keybind_get(int i);
int keybind_set(int i, int vk);
void keybind_reset(void);
int padbind_count(void);
const char* padbind_name(int src);
int padbind_src(int i);
int padbind_from_phys(unsigned hit);
void padbind_set(int i, int src);
void padbind_reset(void);
int backend_pad_kind(void);
void gpu_gl_res_info(float* vram_max, int* scene_w, int* scene_h);
int hotkey_vk(int a); const char* hotkey_name(int vk); const char* hotkey_label(int a);
int hotkey_set(int a, int vk); void hotkey_reset(void);
extern char g_exename[], g_exedir[];
}

/* ---------------------------------------------------------------- input queue (any thread -> GL thread) */
enum { EV_KEY, EV_CHAR, EV_MOUSE_POS, EV_MOUSE_BTN, EV_WHEEL, EV_PAD, EV_BACK };
struct Ev { int type, a, b; float f; };
static Ev g_q[256]; static int g_qn;
static volatile LONG g_open; static volatile bool g_quit_ask;
#ifdef _WIN32
static SRWLOCK g_ql = SRWLOCK_INIT;
static void q_lock(void) { AcquireSRWLockExclusive(&g_ql); }
static void q_unlock(void) { ReleaseSRWLockExclusive(&g_ql); }
static void set_open(LONG v) { InterlockedExchange(&g_open, v); }
#else
static pthread_mutex_t g_ql = PTHREAD_MUTEX_INITIALIZER;
static void q_lock(void) { pthread_mutex_lock(&g_ql); }
static void q_unlock(void) { pthread_mutex_unlock(&g_ql); }
static void set_open(LONG v) { __atomic_store_n(&g_open, v, __ATOMIC_SEQ_CST); }
#endif

#define HOTKEY_ROW 1000   /* g_capture at or above this: the Shortcuts row (HK_* in rt.h) waiting for a key */
#define HOTKEY_N 9
static volatile int g_capture = -1;   /* Controls tab: the Switch button waiting for a new key or controller button */

static void push(int type, int a, int b, float f) {
  q_lock();
  if (g_qn < 256) { g_q[g_qn].type = type; g_q[g_qn].a = a; g_q[g_qn].b = b; g_q[g_qn].f = f; g_qn++; }
  q_unlock();
}

static ImGuiKey vk_to_key(int vk) {
  switch (vk) {
    case VK_TAB: return ImGuiKey_Tab; case VK_LEFT: return ImGuiKey_LeftArrow; case VK_RIGHT: return ImGuiKey_RightArrow;
    case VK_UP: return ImGuiKey_UpArrow; case VK_DOWN: return ImGuiKey_DownArrow; case VK_PRIOR: return ImGuiKey_PageUp;
    case VK_NEXT: return ImGuiKey_PageDown; case VK_HOME: return ImGuiKey_Home; case VK_END: return ImGuiKey_End;
    case VK_DELETE: return ImGuiKey_Delete; case VK_BACK: return ImGuiKey_Backspace; case VK_SPACE: return ImGuiKey_Space;
    case VK_RETURN: return ImGuiKey_Enter; case VK_ESCAPE: return ImGuiKey_Escape;
    case VK_SHIFT: return ImGuiKey_LeftShift; case VK_CONTROL: return ImGuiKey_LeftCtrl; case VK_MENU: return ImGuiKey_LeftAlt;
  }
  return ImGuiKey_None;
}

extern "C" int menu_is_open(void) { return g_open != 0; }
extern "C" void menu_toggle(void) { set_open(!g_open); }
/* window thread: keys while the menu is open (Esc closes it) */
extern "C" void menu_key(int vk, int down) {
  /* Esc cancels a key change, then the quit question, then closes the menu */
  if (vk == VK_ESCAPE) { if (down) { if (g_capture >= 0) g_capture = -1; else if (g_quit_ask) push(EV_BACK, 0, 0, 0); else menu_toggle(); } return; }
  push(EV_KEY, vk, down, 0);
}
extern "C" void menu_char(unsigned c) { push(EV_CHAR, (int)c, 0, 0); }
extern "C" void menu_mouse_pos(int x, int y) { push(EV_MOUSE_POS, x, y, 0); }
extern "C" void menu_mouse_button(int b, int down) { push(EV_MOUSE_BTN, b, down, 0); }
extern "C" void menu_wheel(float d) { push(EV_WHEEL, 0, 0, d); }

/* game thread (video_poll): the first pad's XInput buttons, LT/RT as 0x10000/0x20000 and the left stick's directions
   as 0x40000 up, 0x80000 down, 0x100000 left, 0x200000 right. View+Menu together toggles the menu */
extern "C" void menu_pad(unsigned buttons, int connected) {
  static unsigned prev; static int combo;
  if (!connected) { if (prev && g_open) push(EV_PAD, 0, (int)prev, 0); prev = 0; return; }
  int both = (buttons & 0x0030) == 0x0030;
  if (both && !combo) { g_capture = -1; menu_toggle(); }
  combo = both;
  if (g_open && buttons != prev) push(EV_PAD, (int)buttons, (int)prev, 0);
  prev = buttons;
}

/* ---------------------------------------------------------------- settings helpers */
static int iv(const char* k, int def) { char d[16]; snprintf(d, sizeof d, "%d", def); return atoi(ini_value(k, d)); }
static float fv(const char* k, float def) { char d[16]; snprintf(d, sizeof d, "%g", def); return (float)atof(ini_value(k, d)); }
static void seti(const char* k, int v) { char s[16]; snprintf(s, sizeof s, "%d", v); ini_set_apply(k, s); }
static void setf(const char* k, float v) { char s[16]; snprintf(s, sizeof s, "%.2f", v); ini_set_apply(k, s); }

/* ---------------------------------------------------------------- look */
static const ImU32 C_PANEL = IM_COL32(18, 21, 34, 250), C_LINE = IM_COL32(255, 255, 255, 20), C_TEXT = IM_COL32(238, 240, 247, 255),
  C_LABEL = IM_COL32(190, 195, 212, 255), C_MUTED = IM_COL32(124, 131, 156, 255), C_ACCENT = IM_COL32(255, 200, 56, 255),
  C_ON_ACCENT = IM_COL32(28, 22, 6, 255), C_FOCUS = IM_COL32(255, 200, 56, 34), C_HOVER = IM_COL32(255, 255, 255, 12),
  C_TRACK = IM_COL32(46, 52, 76, 255), C_KNOB = IM_COL32(236, 238, 245, 255), C_DANGER = IM_COL32(255, 104, 104, 255),
  C_OK = IM_COL32(112, 222, 138, 255), C_WARN = IM_COL32(255, 186, 84, 255), C_PAD = IM_COL32(52, 58, 84, 255),
  C_PAD_EDGE = IM_COL32(150, 158, 185, 255);
static ImVec4 col4(ImU32 c) { return ImGui::ColorConvertU32ToFloat4(c); }

static bool g_ready;
static float g_scale = 1;
static ImFont *g_font, *g_bold, *g_title;

static bool file_exists(const char* p) { FILE* f = fopen(p, "rb"); if (f) fclose(f); return f != NULL; }

static void setup(int h) {
  IMGUI_CHECKVERSION(); ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = NULL; io.LogFilename = NULL;
  g_scale = h >= 2000 ? 2.0f : h >= 1400 ? 1.5f : h >= 1000 ? 1.25f : 1.0f;
  /* Segoe UI (and its semibold) from Windows, else a common Linux sans font, else the built-in font */
  char font[512] = "", bold[512] = "";
#ifdef _WIN32
  char dir[MAX_PATH]; GetWindowsDirectoryA(dir, MAX_PATH);
  snprintf(font, sizeof font, "%s\\Fonts\\segoeui.ttf", dir); snprintf(bold, sizeof bold, "%s\\Fonts\\seguisb.ttf", dir);
#else
  static const char* const fonts[][2] = {
    {"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"},
    {"/usr/share/fonts/TTF/DejaVuSans.ttf", "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf"},
    {"/usr/share/fonts/dejavu/DejaVuSans.ttf", "/usr/share/fonts/dejavu/DejaVuSans-Bold.ttf"},
    {"/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf", "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans-Bold.ttf"},
    {"/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf", "/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf"},
    {"/usr/share/fonts/noto/NotoSans-Regular.ttf", "/usr/share/fonts/noto/NotoSans-Bold.ttf"},
    {"/usr/share/fonts/google-noto/NotoSans-Regular.ttf", "/usr/share/fonts/google-noto/NotoSans-Bold.ttf"},
    {"/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf", "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf"},
    {"/usr/share/fonts/liberation-sans/LiberationSans-Regular.ttf", "/usr/share/fonts/liberation-sans/LiberationSans-Bold.ttf"},
    {"/usr/share/fonts/TTF/LiberationSans-Regular.ttf", "/usr/share/fonts/TTF/LiberationSans-Bold.ttf"}};
  for (auto& f : fonts) if (file_exists(f[0])) { snprintf(font, sizeof font, "%s", f[0]); snprintf(bold, sizeof bold, "%s", f[1]); break; }
#endif
  if (!file_exists(font)) *font = 0;
  if (!*font || !file_exists(bold)) snprintf(bold, sizeof bold, "%s", font);
  if (*font) {
    g_font = io.Fonts->AddFontFromFileTTF(font, 20.0f * g_scale);
    g_bold = io.Fonts->AddFontFromFileTTF(bold, 20.0f * g_scale);
    g_title = io.Fonts->AddFontFromFileTTF(bold, 30.0f * g_scale);
  } else {
    ImFontConfig c; c.SizePixels = 13.0f * g_scale; g_font = g_bold = io.Fonts->AddFontDefault(&c);
    ImFontConfig t; t.SizePixels = 20.0f * g_scale; g_title = io.Fonts->AddFontDefault(&t);
  }
  ImGui::StyleColorsDark();
  ImGuiStyle& st = ImGui::GetStyle();
  st.WindowRounding = 18; st.ChildRounding = 0; st.PopupRounding = 14; st.FrameRounding = 8; st.GrabRounding = 8;
  st.WindowPadding = ImVec2(30, 24); st.ItemSpacing = ImVec2(10, 4); st.FramePadding = ImVec2(12, 7);
  st.WindowBorderSize = 1; st.PopupBorderSize = 1; st.ScrollbarSize = 10; st.ScrollbarRounding = 8;
  ImVec4* c = st.Colors;
  c[ImGuiCol_WindowBg] = c[ImGuiCol_PopupBg] = col4(C_PANEL); c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
  c[ImGuiCol_Border] = col4(C_LINE); c[ImGuiCol_Text] = col4(C_TEXT); c[ImGuiCol_TextDisabled] = col4(C_MUTED);
  c[ImGuiCol_FrameBg] = ImVec4(0.06f, 0.07f, 0.12f, 1); c[ImGuiCol_FrameBgHovered] = c[ImGuiCol_FrameBgActive] = ImVec4(0.09f, 0.10f, 0.16f, 1);
  c[ImGuiCol_TextSelectedBg] = ImVec4(1.0f, 0.78f, 0.22f, 0.35f);
  c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0); c[ImGuiCol_ScrollbarGrab] = ImVec4(1, 1, 1, 0.12f);
  c[ImGuiCol_ScrollbarGrabHovered] = c[ImGuiCol_ScrollbarGrabActive] = ImVec4(1, 1, 1, 0.22f);
  c[ImGuiCol_Button] = col4(C_TRACK); c[ImGuiCol_ButtonHovered] = ImVec4(0.25f, 0.28f, 0.40f, 1); c[ImGuiCol_ButtonActive] = col4(C_ACCENT);
  c[ImGuiCol_ModalWindowDimBg] = ImVec4(0, 0, 0, 0.45f);
  st.ScaleAllSizes(g_scale);
  ImGui_ImplOpenGL3_Init("#version 430");
  g_ready = true;
}

/* the [Controller] line (main.c INI_PADS) of each Controls row (INI_KEYS order), -1 for the stick directions, which a
   controller's sticks always drive */
static int pad_line(int row) { return row < 14 ? row : row == 22 ? 14 : row == 23 ? 15 : -1; }

/* ---------------------------------------------------------------- navigation */
struct Nav { bool up, down, left, right, accept, back, prev_tab, next_tab; };
static Nav g_nav;               /* this frame's menu actions, from the keyboard and the pad */
static bool g_pad_hints;        /* the last menu input came from a pad: the footer shows pad buttons */
static unsigned g_pad_now;      /* pad buttons held, for d-pad auto repeat */

static void drain(void) {
  ImGuiIO& io = ImGui::GetIO();
  bool typing = io.WantTextInput;   /* a text box has the keyboard (as of last frame): keys type, they don't navigate */
  static bool held[256];            /* keys down: an auto-repeat press can't answer a key change it started */
  g_nav = Nav();
  q_lock();
  for (int i = 0; i < g_qn; i++) {
    Ev& e = g_q[i];
    switch (e.type) {
      case EV_KEY: {
        bool rep = held[e.a & 255]; held[e.a & 255] = e.b != 0;
        if (g_capture >= HOTKEY_ROW && e.b) { g_pad_hints = false; if (!rep && hotkey_set(g_capture - HOTKEY_ROW, e.a)) g_capture = -1; break; }
        if (g_capture >= 0 && e.b) { g_pad_hints = false; if (!rep && keybind_set(g_capture, e.a)) g_capture = -1; break; }   /* the press is the answer */
        /* ImGui gets releases always (no key stays held there) and presses only while typing, so Tab and the arrows
           can't move its own focus around */
        ImGuiKey k = vk_to_key(e.a);
        if (k != ImGuiKey_None && (typing || !e.b)) io.AddKeyEvent(k, e.b != 0);
        if (e.a == VK_CONTROL) io.AddKeyEvent(ImGuiMod_Ctrl, e.b != 0); if (e.a == VK_SHIFT) io.AddKeyEvent(ImGuiMod_Shift, e.b != 0);
        if (!e.b || typing) break;
        g_pad_hints = false;
        switch (e.a) {
          case VK_UP: g_nav.up = true; break; case VK_DOWN: g_nav.down = true; break;
          case VK_LEFT: g_nav.left = true; break; case VK_RIGHT: g_nav.right = true; break;
          case VK_RETURN: case VK_SPACE: g_nav.accept = true; break;
          case 'Q': case VK_PRIOR: g_nav.prev_tab = true; break;
          case 'E': case VK_NEXT: case VK_TAB: g_nav.next_tab = true; break;
        }
        break; }
      case EV_CHAR: if (typing) io.AddInputCharacter((unsigned)e.a); break;   /* not the Space that opened a text box */
      case EV_BACK: g_nav.back = true; break;
      case EV_MOUSE_POS: io.AddMousePosEvent((float)e.a, (float)e.b); break;
      case EV_MOUSE_BTN: g_pad_hints = false; io.AddMouseButtonEvent(e.a, e.b != 0); break;
      case EV_WHEEL: io.AddMouseWheelEvent(0, e.f); break;
      case EV_PAD: {
        unsigned now = (unsigned)e.a, hit = now & ~(unsigned)e.b;
        g_pad_now = now;
        if (hit) g_pad_hints = true;
        if (g_capture >= 0) {   /* a controller button is the answer; the stick and rows without a controller button wait */
          int line = pad_line(g_capture), src = padbind_from_phys(hit & 0x3FFFF);
          if (line >= 0 && src >= 0) { padbind_set(line, src); g_capture = -1; }
          break;
        }
        hit |= hit >> 18;   /* the left stick moves like the d-pad */
        if (hit & 0x0001) g_nav.up = true; if (hit & 0x0002) g_nav.down = true;
        if (hit & 0x0004) g_nav.left = true; if (hit & 0x0008) g_nav.right = true;
        if (hit & 0x1000) g_nav.accept = true; if (hit & 0x2000) g_nav.back = true;
        if (hit & 0x0100) g_nav.prev_tab = true; if (hit & 0x0200) g_nav.next_tab = true;
        break; }
    }
  }
  g_qn = 0;
  q_unlock();
}

/* a held d-pad direction repeats after 0.4 s, every 0.08 s (pads only send changes; the keyboard repeats by itself) */
static void pad_repeat(float dt) {
  static float held[4];
  bool* dir[4] = {&g_nav.up, &g_nav.down, &g_nav.left, &g_nav.right};
  for (int i = 0; i < 4; i++) {
    if (!(g_pad_now & ((1u << i) | (0x40000u << i)))) { held[i] = 0; continue; }
    held[i] += dt;
    if (held[i] > 0.4f) { held[i] -= 0.08f; *dir[i] = true; }
  }
}

/* ---------------------------------------------------------------- button glyphs, drawn, no image files */
/* kind 0 round face button, 1 shoulder, 2 small round (+ -), 3 d-pad with one arm lit (dir 0 up, 1 down, 2 left,
   3 right; -1 = up and down lit), 4 stick (L or R) with an arrow (dir as the d-pad; -1 = click), 5 keyboard key */
static void glyph(int kind, const char* label, int dir, float h = 0, ImU32 txt = C_TEXT) {
  if (h <= 0) h = ImGui::GetFrameHeight();
  ImFont* f = g_bold; float fs = h * 0.5f;
  float w = kind == 1 ? h * 1.5f : kind == 5 ? fmaxf(h, f->CalcTextSizeA(fs, FLT_MAX, 0, label).x + h * 0.6f) : h;
  ImVec2 p = ImGui::GetCursorScreenPos(), c(p.x + w * 0.5f, p.y + h * 0.5f);
  ImDrawList* d = ImGui::GetWindowDrawList();
  const ImU32 fill = IM_COL32(44, 49, 70, 255), edge = IM_COL32(170, 176, 198, 255), lit = C_ACCENT;
  float r = h * 0.45f;
  if (kind == 0 || kind == 2 || kind == 4) { float rr = kind == 2 ? r * 0.8f : r; d->AddCircleFilled(c, rr, fill); d->AddCircle(c, rr, edge, 0, 1.5f); }
  if (kind == 1) { d->AddRectFilled(ImVec2(p.x, p.y + h * 0.12f), ImVec2(p.x + w, p.y + h * 0.88f), fill, h * 0.3f); d->AddRect(ImVec2(p.x, p.y + h * 0.12f), ImVec2(p.x + w, p.y + h * 0.88f), edge, h * 0.3f, 0, 1.5f); }
  if (kind == 5) { d->AddRectFilled(ImVec2(p.x, p.y + h * 0.08f), ImVec2(p.x + w, p.y + h * 0.92f), fill, h * 0.18f); d->AddRect(ImVec2(p.x, p.y + h * 0.08f), ImVec2(p.x + w, p.y + h * 0.92f), edge, h * 0.18f, 0, 1.5f); }
  if (kind == 3) {
    float a = h * 0.16f, b = r;
    const ImVec2 arm[4][2] = {{ImVec2(c.x - a, c.y - b), ImVec2(c.x + a, c.y - a)}, {ImVec2(c.x - a, c.y + a), ImVec2(c.x + a, c.y + b)},
                              {ImVec2(c.x - b, c.y - a), ImVec2(c.x - a, c.y + a)}, {ImVec2(c.x + a, c.y - a), ImVec2(c.x + b, c.y + a)}};
    d->AddRectFilled(ImVec2(c.x - a, c.y - a), ImVec2(c.x + a, c.y + a), fill);
    for (int i = 0; i < 4; i++) d->AddRectFilled(arm[i][0], arm[i][1], i == dir || (dir < 0 && i < 2) ? lit : fill, 2);
    d->AddRect(ImVec2(c.x - a, c.y - b), ImVec2(c.x + a, c.y + b), edge, 2); d->AddRect(ImVec2(c.x - b, c.y - a), ImVec2(c.x + b, c.y + a), edge, 2);
  } else if (kind == 4 && dir >= 0) {
    static const float dx[4] = {0, 0, -1, 1}, dy[4] = {-1, 1, 0, 0};
    float t = r * 0.95f, s2 = r * 0.35f, x = c.x + dx[dir] * t, y = c.y + dy[dir] * t;   /* arrow tip on the rim */
    d->AddTriangleFilled(ImVec2(x, y), ImVec2(x - dx[dir] * s2 - dy[dir] * s2, y - dy[dir] * s2 - dx[dir] * s2),
                         ImVec2(x - dx[dir] * s2 + dy[dir] * s2, y - dy[dir] * s2 + dx[dir] * s2), lit);
  } else if (kind == 4) d->AddCircle(c, r * 0.6f, lit, 0, 2);   /* click: a pressed ring */
  if (label && kind != 3) { ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0, label); d->AddText(f, fs, ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), txt, label); }
  ImGui::Dummy(ImVec2(w, h));
}

/* ---------------------------------------------------------------- rows */
static int g_tab, g_sel, g_row, g_nrows;
static bool g_moved;                 /* the focus moved by keys or pad this frame: scroll it into view */
static const char* g_help;           /* the focused row's description, shown in the footer */
static float g_rowh, g_valw;

struct Row { bool focus, pressed, active; ImVec2 a, b; float vx0, vx1; };   /* value area: vx0..vx1 */

/* every row starts here: one hit area (all of it, or only the label part when a widget sits in the value area),
   the focus highlight and the label. Call row_end() after */
static Row row(const char* label, const char* help, bool label_only_hit = false, ImU32 label_col = 0) {
  Row r; int i = g_row++;
  ImGuiIO& io = ImGui::GetIO();
  float w = ImGui::GetContentRegionAvail().x, h = g_rowh, s = g_scale;
  ImVec2 p = ImGui::GetCursorScreenPos();
  if (i == g_sel && g_moved) {
    float top = ImGui::GetWindowPos().y, bot = top + ImGui::GetWindowHeight();
    if (p.y < top || p.y + h > bot) ImGui::SetScrollHereY(0.35f);
  }
  ImGui::PushID(i);
  r.pressed = ImGui::InvisibleButton("##row", ImVec2(label_only_hit ? w - g_valw : w, h));
  r.active = ImGui::IsItemActive();
  bool hover = ImGui::IsItemHovered();
  if (hover && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0)) g_sel = i;   /* only a moving pointer takes the focus from the pad */
  if (r.pressed || ImGui::IsItemActivated()) g_sel = i;
  r.focus = i == g_sel;
  if (r.focus) g_help = help;
  r.a = p; r.b = ImVec2(p.x + w, p.y + h); r.vx1 = r.b.x - 16 * s; r.vx0 = r.vx1 - g_valw + 16 * s;
  ImDrawList* d = ImGui::GetWindowDrawList();
  if (r.focus) { d->AddRectFilled(r.a, r.b, C_FOCUS, 10 * s); d->AddRectFilled(r.a, ImVec2(p.x + 4 * s, r.b.y), C_ACCENT, 2 * s); }
  else if (hover) d->AddRectFilled(r.a, r.b, C_HOVER, 10 * s);
  float ty = p.y + (h - ImGui::GetFontSize()) * 0.5f;
  d->AddText(r.focus ? g_bold : g_font, ImGui::GetFontSize(), ImVec2(p.x + 20 * s, ty), label_col ? label_col : r.focus ? C_TEXT : C_LABEL, label);
  return r;
}
static void row_end(void) { ImGui::PopID(); }

static void value_text(const Row& r, const char* t, ImU32 col, float x0, float x1, bool center) {
  ImDrawList* d = ImGui::GetWindowDrawList();
  ImVec2 ts = ImGui::CalcTextSize(t);
  float x = center ? (x0 + x1 - ts.x) * 0.5f : x1 - ts.x; if (x < x0) x = x0;
  d->PushClipRect(ImVec2(x0, r.a.y), ImVec2(x1, r.b.y), true);
  d->AddText(ImVec2(x, r.a.y + (g_rowh - ts.y) * 0.5f), col, t);
  d->PopClipRect();
}

static bool switch_row(const char* label, bool* v, const char* help) {
  Row r = row(label, help);
  bool was = *v;
  if (r.pressed || (r.focus && g_nav.accept)) *v = !*v;
  if (r.focus && g_nav.left) *v = false;
  if (r.focus && g_nav.right) *v = true;
  float s = g_scale, th = g_rowh * 0.46f, tw = th * 1.9f, cy = (r.a.y + r.b.y) * 0.5f;
  ImVec2 a(r.vx1 - tw, cy - th * 0.5f), b(r.vx1, cy + th * 0.5f);
  ImDrawList* d = ImGui::GetWindowDrawList();
  d->AddRectFilled(a, b, *v ? C_ACCENT : C_TRACK, th * 0.5f);
  float kx = *v ? b.x - th * 0.5f : a.x + th * 0.5f;
  d->AddCircleFilled(ImVec2(kx, cy), th * 0.5f - 3 * s, *v ? C_ON_ACCENT : C_KNOB, 24);
  value_text(r, *v ? "On" : "Off", *v ? C_TEXT : C_MUTED, r.vx0, a.x - 12 * s, false);
  row_end();
  return *v != was;
}
static bool toggle(const char* label, const char* key, int def, const char* help) {
  bool on = iv(key, def) != 0;
  if (switch_row(label, &on, help)) seti(key, on ? 1 : 0);
  return on;
}

/* left/right (or a click on either half) steps through the choices, A steps forward */
static bool choice_row(const char* label, const char* const* names, int n, int* sel, const char* help) {
  Row r = row(label, help);
  int was = *sel;
  if (n > 0) {
    ImGuiIO& io = ImGui::GetIO();
    if (r.pressed) *sel += io.MousePos.x < (r.vx0 + r.vx1) * 0.5f && io.MousePos.x >= r.vx0 ? -1 : 1;
    if (r.focus && g_nav.left) (*sel)--;
    if (r.focus && (g_nav.right || g_nav.accept)) (*sel)++;
    *sel = (*sel % n + n) % n;
  }
  float s = g_scale, cy = (r.a.y + r.b.y) * 0.5f, t = g_rowh * 0.14f;
  ImU32 arrow = r.focus ? C_ACCENT : C_MUTED;
  ImDrawList* d = ImGui::GetWindowDrawList();
  d->AddTriangleFilled(ImVec2(r.vx0, cy), ImVec2(r.vx0 + t * 1.3f, cy - t), ImVec2(r.vx0 + t * 1.3f, cy + t), arrow);
  d->AddTriangleFilled(ImVec2(r.vx1, cy), ImVec2(r.vx1 - t * 1.3f, cy - t), ImVec2(r.vx1 - t * 1.3f, cy + t), arrow);
  value_text(r, n > 0 ? names[*sel] : "", C_TEXT, r.vx0 + t * 2.4f, r.vx1 - t * 2.4f, true);
  if (n > 1 && n <= 12) {   /* small dots: where this choice sits in the list */
    float gap = 9 * s, x = (r.vx0 + r.vx1) * 0.5f - gap * (n - 1) * 0.5f, y = r.b.y - 7 * s;
    for (int i = 0; i < n; i++) d->AddCircleFilled(ImVec2(x + gap * i, y), 2.2f * s, i == *sel ? arrow : C_TRACK, 8);
  }
  row_end();
  return *sel != was;
}
/* an .ini choice; numbers compare as numbers ("1.0" = "1") */
static void combo(const char* label, const char* key, const char* const* names, const char* const* values, int n, const char* def, const char* help) {
  const char* cur = ini_value(key, def); int sel = 0;
  for (int i = 0; i < n; i++) if (!strcmp(cur, values[i]) || (values[i][0] >= '0' && values[i][0] <= '9' && atof(cur) == atof(values[i]))) { sel = i; break; }
  if (choice_row(label, names, n, &sel, help)) ini_set_apply(key, values[sel]);
}

static bool slider_row(const char* label, int* v, int lo, int hi, int step, const char* fmt, const char* help) {
  Row r = row(label, help);
  int was = *v;
  float s = g_scale, cy = (r.a.y + r.b.y) * 0.5f, numw = ImGui::CalcTextSize("100%").x + 14 * s;
  float x0 = r.vx0, x1 = r.vx1 - numw;
  ImGuiIO& io = ImGui::GetIO();
  if (r.active && io.MouseDown[0] && io.MouseClickedPos[0].x >= x0 - 8 * s) {   /* drag on the bar sets the value */
    float t = (io.MousePos.x - x0) / (x1 - x0); t = t < 0 ? 0 : t > 1 ? 1 : t;
    *v = lo + (int)((hi - lo) * t / step + 0.5f) * step;
  }
  if (r.focus && g_nav.left) *v -= step;
  if (r.focus && g_nav.right) *v += step;
  if (*v < lo) *v = lo; if (*v > hi) *v = hi;
  float t = (float)(*v - lo) / (hi - lo), th = 6 * s, kx = x0 + (x1 - x0) * t;
  ImDrawList* d = ImGui::GetWindowDrawList();
  d->AddRectFilled(ImVec2(x0, cy - th * 0.5f), ImVec2(x1, cy + th * 0.5f), C_TRACK, th);
  d->AddRectFilled(ImVec2(x0, cy - th * 0.5f), ImVec2(kx, cy + th * 0.5f), C_ACCENT, th);
  d->AddCircleFilled(ImVec2(kx, cy), 10 * s, r.focus ? C_ACCENT : C_KNOB, 24);
  char num[16]; snprintf(num, sizeof num, fmt, *v);
  value_text(r, num, C_TEXT, x1, r.vx1, false);
  row_end();
  return *v != was;
}

static bool button_row(const char* label, const char* help, const char* value = NULL, ImU32 col = 0) {
  Row r = row(label, help, false, col);
  bool go = r.pressed || (r.focus && g_nav.accept);
  float cy = (r.a.y + r.b.y) * 0.5f, t = g_rowh * 0.12f;
  ImU32 c = r.focus ? C_ACCENT : C_MUTED;
  ImDrawList* d = ImGui::GetWindowDrawList();
  d->AddLine(ImVec2(r.vx1 - t, cy - t), ImVec2(r.vx1, cy), c, 2.2f * g_scale); d->AddLine(ImVec2(r.vx1, cy), ImVec2(r.vx1 - t, cy + t), c, 2.2f * g_scale);
  if (value) value_text(r, value, C_MUTED, r.vx0, r.vx1 - t * 2.5f, false);
  row_end();
  return go;
}

/* a text box in the value area: click it, or A/Enter on the row, then type; Enter or a click elsewhere ends it */
static bool text_row(const char* label, char* buf, int size, const char* help) {
  Row r = row(label, help, true);
  ImGui::SetCursorScreenPos(ImVec2(r.vx0, r.a.y + (g_rowh - ImGui::GetFrameHeight()) * 0.5f));
  if (r.focus && g_nav.accept) ImGui::SetKeyboardFocusHere();
  ImGui::SetNextItemWidth(r.vx1 - r.vx0);
  ImGui::PushStyleColor(ImGuiCol_Border, r.focus ? C_ACCENT : C_LINE); ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1);
  bool ch = ImGui::InputText("##t", buf, size);
  if (ImGui::IsItemActivated()) g_sel = g_row - 1;
  ImGui::PopStyleVar(); ImGui::PopStyleColor();
  ImGui::SetCursorScreenPos(ImVec2(r.a.x, r.b.y));
  ImGui::Dummy(ImVec2(0, 0));
  row_end();
  return ch;
}

static void section(const char* t) {
  ImGui::Dummy(ImVec2(0, 10 * g_scale));
  ImGui::PushFont(g_bold, 0.0f); ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 20 * g_scale);
  ImGui::PushStyleColor(ImGuiCol_Text, col4(C_ACCENT)); ImGui::TextUnformatted(t); ImGui::PopStyleColor(); ImGui::PopFont();
  ImGui::Dummy(ImVec2(0, 2 * g_scale));
}
static void info(ImU32 c, const char* fmt, ...) {
  float x = ImGui::GetCursorPosX(); ImGui::SetCursorPosX(x + 20 * g_scale);
  ImGui::PushTextWrapPos(ImGui::GetContentRegionMax().x - 16 * g_scale);
  ImGui::PushStyleColor(ImGuiCol_Text, col4(c)); va_list a; va_start(a, fmt); ImGui::TextWrappedV(fmt, a); va_end(a); ImGui::PopStyleColor();
  ImGui::PopTextWrapPos();
  ImGui::Dummy(ImVec2(0, 2 * g_scale));
}

/* ---------------------------------------------------------------- tabs */
static const char* const NEXT_START = "Applies the next time the game starts.";

static void tab_game(void) {
  if (button_row("Resume", "Back to the game. Esc or B do the same.")) set_open(0);
  bool fs = backend_is_fullscreen() != 0;
  if (switch_row("Fullscreen", &fs, "F11 or Alt+Enter also switch it.")) { backend_request_fullscreen(fs ? 1 : 0); seti("fullscreen", fs ? 1 : 0); }
  toggle("Skip the opening movie", "skip_intro", 1, "Plays only 1 second of the 3-minute intro. Applies the next time the game starts.");
  static const char* const ln[] = {"English (US)", "English (UK)", "Portuguese (Brazil)", "Spanish (Latin America)", "Spanish (Spain)", "French", "German", "Italian", "Japanese"};
  static const char* const lv[] = {"1", "12", "17", "14", "5", "2", "3", "4", "0"};
  combo("Game language", "language", ln, lv, 9, "1", NEXT_START);
  if (button_row("Quit game", "Closes OpenJamboree. Anything the game hasn't saved is lost.", NULL, C_DANGER)) g_quit_ask = true;
}

static void tab_graphics(void) {
  section("Image quality");
  static const char* const dn[] = {"TV mode: 1080p (sharper)", "Handheld mode: 720p (lighter)"};
  static const char* const dv[] = {"1", "0"};
  combo("Console mode", "docked", dn, dv, 2, "1", "The game draws in 1080p in TV mode and 720p in handheld mode. Applies the next time the game starts.");
  static const char* const rn[] = {"25% (weakest PCs)", "50% (fastest)", "75%", "100% (native)", "125%", "150%", "200%", "250%", "300%", "400%"};
  static const char* const rv[] = {"0.25", "0.5", "0.75", "1", "1.25", "1.5", "2", "2.5", "3", "4"};
  combo("Internal resolution", "resolution", rn, rv, 10, "1",
        "3D resolution relative to the console's. 1080p x 150% = 1620p, x 200% = 4K; cards like an RTX 3060 handle 150% to 200%. Changes right away.");
  toggle("Dynamic resolution", "dynamic_resolution", 0, "Lowers the resolution by itself when the graphics card can't keep up, to hold 60 FPS.");
  if (iv("dynamic_resolution", 0)) {
    int m = (int)(fv("dynamic_resolution_min", 0.6f) * 100 + 0.5f);
    if (slider_row("Minimum resolution", &m, 25, 100, 5, "%d%%", "How low dynamic resolution may go.")) setf("dynamic_resolution_min", m / 100.0f);
  }
  { float vm; int w, h; gpu_gl_res_info(&vm, &w, &h); float f = fv("resolution", 1);
    if (w > 0 && h > 0) info(C_MUTED, "Rendering the 3D scene at %d x %d%s", (int)(w * f + 0.5f), (int)(h * f + 0.5f),
                             vm > 1 && f > vm + 0.01f ? " (limited by the graphics card's free memory)" : ""); }
  { /* aspect_ratio (main.c swr_aspect_ini); compared as text: combo's number match would take "16:10" for "16:9" */
    static const char* const arn[] = {"16:9 (console)", "16:10", "21:9", "32:9", "Window's shape"};
    static const char* const arv[] = {"16:9", "16:10", "21:9", "32:9", "window"};
    const char* cur = ini_value("aspect_ratio", "16:9"); int sel = 0;
    for (int i = 0; i < 5; i++) if (!strcmp(cur, arv[i])) sel = i;
    if (choice_row("Aspect ratio", arn, 5, &sel, "21:9 and 32:9 show more of the scene at the sides on ultrawide screens. "
                   "Window's shape fills the window. Raise the internal resolution for a sharper wide picture. Changes right away."))
      ini_set_apply("aspect_ratio", arv[sel]);
    if (sel) toggle("Widescreen HUD", "wide_hud", 1, "On keeps the HUD and menus at their normal shape, centred. Off stretches them to the screen.");
  }
  static const char* const an[] = {"Game default", "2x", "4x", "8x", "16x"};
  static const char* const av[] = {"0", "2", "4", "8", "16"};
  combo("Texture filtering", "anisotropic_filtering", an, av, 5, "0",
        "Anisotropic filtering keeps roads and floors sharp at an angle. 16x costs little on most graphics cards.");
  toggle("Shadows", "shadows", 1, "Turning them off gains FPS on weak graphics cards.");
  section("Loading");
  toggle("Save converted textures to disk", "texture_cache", 1, "Makes loading screens much shorter from the second time on. Applies the next time the game starts.");
  section("Smoothness");
  static const char* const fn[] = {"60 (like the console)", "30 (weak PCs)", "90", "120", "Unlimited"};
  static const char* const fvv[] = {"60", "30", "90", "120", "0"};
  combo("FPS limit", "fps_limit", fn, fvv, 5, "60",
        "60 matches the console. 30 draws every other frame while the game keeps its normal speed. Above 60 only works the graphics card harder.");
  toggle("FPS counter", "show_fps", 0, "Frames per second and frame time in the top-left corner. Not in screenshots or recordings.");
  { /* lsfg/lsfg_target/lsfg_multiplier (main.c lsfg_ini); generation only inserts displayed images, the game's own 60 Hz update never changes */
    static const char* const lfn[] = {"Off", "Up to 60 (smooth the dips)", "120 (x2, smoother)"};
    int sel = !strcmp(ini_value("lsfg", "1"), "0") ? 0 : atoi(ini_value("lsfg_target", "60")) >= 120 ? 2 : 1;
    if (choice_row("Frame generation", lfn, 3, &sel, "Generated images between real frames smooth the motion past 60 FPS. Needs your own Lossless.dll; "
                   "the game stays at 60 and generation pauses in online play. Enabling it after starting with it off needs a restart."))
      { ini_set_apply("lsfg", sel ? "1" : "0");
        if (sel) { ini_set_apply("lsfg_target", sel == 2 ? "120" : "60"); ini_set_apply("lsfg_multiplier", "2"); } }
  }
  toggle("Force V-Sync", "forced_vsync", 0, "Removes tearing, but can lower the FPS on slow PCs.");
  toggle("Compile shaders in the background", "shader_thread", 1, "Avoids small hitches when a new effect shows up.");
}

static void tab_audio(void) {
  int vol = iv("volume", 100);
  if (slider_row("Game volume", &vol, 0, 100, 5, "%d%%", "Changes right away.")) seti("volume", vol);
  toggle("Smooth audio slowdown", "audio_slowdown", 1, "When the PC can't keep up, the sound slows down smoothly instead of crackling. Every sound still plays.");
}

/* controller buttons (main.c PAD_NAMES order: A B X Y LB RB LT RT Back Start Up Down Left Right LS RS, XInput's layout,
   which SDL gives every pad) as each controller labels them. kind: backend_pad_kind (0 none = Xbox names, 1 Xbox,
   2 PlayStation 4, 3 PlayStation 5, 4 Switch, where the bottom button is B) */
static const char* pad_label(int src, int kind) {
  static const char* const xb[16] = {"A", "B", "X", "Y", "LB", "RB", "LT", "RT", "View", "Menu", "D-pad up", "D-pad down", "D-pad left", "D-pad right", "LS click", "RS click"};
  static const char* const ps[16] = {"Cross", "Circle", "Square", "Triangle", "L1", "R1", "L2", "R2", "Share", "Options", "D-pad up", "D-pad down", "D-pad left", "D-pad right", "L3", "R3"};
  static const char* const ns[16] = {"B", "A", "Y", "X", "L", "R", "ZL", "ZR", "-", "+", "D-pad up", "D-pad down", "D-pad left", "D-pad right", "L stick click", "R stick click"};
  if (src < 0 || src > 15) return "";
  if (kind == 2 || kind == 3) return kind == 3 && src == 8 ? "Create" : ps[src];
  return kind == 4 ? ns[src] : xb[src];
}
static void pad_glyph(int src, int kind, float h) {
  ImVec2 p = ImGui::GetCursorScreenPos(), c(p.x + h * 0.5f, p.y + h * 0.5f);
  bool ps = kind == 2 || kind == 3;
  if (src < 4 && ps) {   /* PlayStation shapes, in their usual colors */
    glyph(0, NULL, -1, h);
    ImDrawList* d = ImGui::GetWindowDrawList(); float r = h * 0.2f, t = 2.2f * g_scale;
    if (src == 0) { ImU32 k = IM_COL32(124, 178, 236, 255); d->AddLine(ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), k, t); d->AddLine(ImVec2(c.x + r, c.y - r), ImVec2(c.x - r, c.y + r), k, t); }
    if (src == 1) d->AddCircle(c, r * 1.1f, IM_COL32(240, 112, 112, 255), 20, t);
    if (src == 2) d->AddRect(ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), IM_COL32(222, 140, 212, 255), 0, 0, t);
    if (src == 3) d->AddTriangle(ImVec2(c.x, c.y - r * 1.2f), ImVec2(c.x + r * 1.15f, c.y + r * 0.85f), ImVec2(c.x - r * 1.15f, c.y + r * 0.85f), IM_COL32(86, 212, 172, 255), t);
  } else if (src < 4) {   /* Xbox letters in their colors; Switch letters plain */
    static const ImU32 xc[4] = {IM_COL32(110, 200, 80, 255), IM_COL32(232, 88, 84, 255), IM_COL32(70, 148, 232, 255), IM_COL32(244, 196, 50, 255)};
    glyph(0, pad_label(src, kind), -1, h, kind == 4 ? C_TEXT : xc[src]);
  } else if (src < 8) glyph(1, pad_label(src, kind), -1, h);
  else if (src < 10) { if (kind == 4) glyph(2, pad_label(src, kind), -1, h); else glyph(5, pad_label(src, kind), -1, h); }
  else if (src < 14) glyph(3, NULL, src - 10, h);
  else glyph(4, src == 14 ? "L" : "R", -1, h);
}

/* same order as INI_KEYS in main.c */
static const struct { int kind; const char* label; int dir; const char* name; } KEYS[] = {
  {0, "A", -1, "A"}, {0, "B", -1, "B"}, {0, "X", -1, "X"}, {0, "Y", -1, "Y"}, {1, "L", -1, "L"}, {1, "R", -1, "R"},
  {1, "ZL", -1, "ZL"}, {1, "ZR", -1, "ZR"}, {2, "+", -1, "+ (Plus)"}, {2, "-", -1, "- (Minus)"},
  {3, NULL, 0, "D-pad up"}, {3, NULL, 1, "D-pad down"}, {3, NULL, 2, "D-pad left"}, {3, NULL, 3, "D-pad right"},
  {4, "L", 0, "Left stick up"}, {4, "L", 1, "Left stick down"}, {4, "L", 2, "Left stick left"}, {4, "L", 3, "Left stick right"},
  {4, "R", 0, "Right stick up"}, {4, "R", 1, "Right stick down"}, {4, "R", 2, "Right stick left"}, {4, "R", 3, "Right stick right"},
  {4, "L", -1, "Left stick click"}, {4, "R", -1, "Right stick click"}};
static int g_test_pad;   /* SWR_MENU_PAD=<kind> (tests): draw the menu as if that controller were in use */
static int pad_kind(void) { return g_test_pad ? g_test_pad : backend_pad_kind(); }
static float g_capture_left;   /* seconds before a key change gives up (every controller button can be the answer, so B can't cancel) */

/* a table: the Switch button, the keyboard key(s) and the controller button that press it. A row (A, Enter or a click)
   waits for the next key or controller button and binds it */
static void tab_controls(void) {
  float s = g_scale;
  int kind = pad_kind();
  static const char* const pn[] = {"By label (Xbox A = Switch A)", "By position (like a Switch)"};
  int lay = iv("pad_buttons", 0) == 1;
  if (choice_row("Face button layout", pn, 2, &lay, "The controller's default A, B, X and Y. By position: the right button is A, like on a Switch. Changing it resets the controller buttons below.")) {
    seti("pad_buttons", lay); padbind_reset();
  }
  ImGui::Dummy(ImVec2(0, 8 * s));
  float w = ImGui::GetContentRegionAvail().x, ox = ImGui::GetCursorScreenPos().x, c1 = ox + w * 0.36f, c2 = ox + w * 0.64f;
  { /* column headers */
    static const char* const kn[] = {"Controller (none connected)", "Xbox controller", "PlayStation 4 controller", "PlayStation 5 controller", "Switch controller"};
    ImVec2 p = ImGui::GetCursorScreenPos(); ImDrawList* d = ImGui::GetWindowDrawList();
    d->AddText(g_bold, ImGui::GetFontSize(), ImVec2(ox + 20 * s, p.y), C_MUTED, "Switch button");
    d->AddText(g_bold, ImGui::GetFontSize(), ImVec2(c1, p.y), C_MUTED, "Keyboard");
    d->AddText(g_bold, ImGui::GetFontSize(), ImVec2(c2, p.y), C_MUTED, kn[kind >= 0 && kind <= 4 ? kind : 1]);
    ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() + 6 * s));
  }
  int n = keybind_count(); if (n > (int)(sizeof KEYS / sizeof KEYS[0])) n = (int)(sizeof KEYS / sizeof KEYS[0]);
  for (int i = 0; i < n; i++) {
    int line = pad_line(i);
    Row r = row("", line >= 0 ? "A, Enter or a click: then press the new key or controller button. Esc cancels."
                              : "A, Enter or a click: then press the new key. A controller's sticks always work as sticks. Esc cancels.");
    if (r.pressed || (r.focus && g_nav.accept)) g_capture = g_capture == i ? -1 : i;
    ImDrawList* d = ImGui::GetWindowDrawList();
    ImVec2 back = ImGui::GetCursorScreenPos();
    float gh = g_rowh * 0.62f, ty = r.a.y + (g_rowh - ImGui::GetFontSize()) * 0.5f, gy = r.a.y + (g_rowh - gh) * 0.5f;
    ImFont* f = r.focus ? g_bold : g_font; ImU32 tc = r.focus ? C_TEXT : C_LABEL;
    ImGui::SetCursorScreenPos(ImVec2(r.a.x + 20 * s, gy)); glyph(KEYS[i].kind, KEYS[i].label, KEYS[i].dir, gh);
    d->AddText(f, ImGui::GetFontSize(), ImVec2(r.a.x + 20 * s + gh * 1.75f, ty), tc, KEYS[i].name);
    if (g_capture == i) {
      char t[96]; snprintf(t, sizeof t, "%s  (%d)", line >= 0 ? "Press a key or a controller button..." : "Press a key...", (int)g_capture_left + 1);
      d->AddText(g_bold, ImGui::GetFontSize(), ImVec2(c1, ty), C_ACCENT, t);
    } else {
      /* the keys, each as a keycap */
      const char* k = keybind_get(i); char keys[64]; snprintf(keys, sizeof keys, "%s", k);
      float x = c1, kh = gh;
      d->PushClipRect(ImVec2(c1, r.a.y), ImVec2(c2 - 12 * s, r.b.y), true);
      if (!*keys) d->AddText(ImVec2(x, ty), C_MUTED, "(none)");
      for (char* st = keys; *st;) {
        char* e = strchr(st, ','); size_t l = e ? (size_t)(e - st) : strlen(st);
        char one[24]; snprintf(one, sizeof one, "%.*s", (int)l, st); char* o = one; while (*o == ' ') o++;
        if (*o) { ImGui::SetCursorScreenPos(ImVec2(x, gy)); glyph(5, o, -1, kh); x = ImGui::GetItemRectMax().x + 8 * s; }
        if (!e) break; st = e + 1;
      }
      d->PopClipRect();
      /* the controller button */
      ImGui::SetCursorScreenPos(ImVec2(c2, gy));
      if (line >= 0) { int src = padbind_src(line); pad_glyph(src, kind, gh); d->AddText(f, ImGui::GetFontSize(), ImVec2(ImGui::GetItemRectMax().x + 10 * s, ty), tc, pad_label(src, kind)); }
      else { glyph(4, i < 18 ? "L" : "R", -1, gh); d->AddText(f, ImGui::GetFontSize(), ImVec2(ImGui::GetItemRectMax().x + 10 * s, ty), C_MUTED, i < 18 ? "Left stick" : "Right stick"); }
    }
    ImGui::SetCursorScreenPos(back);
    row_end();
  }
  if (button_row("Reset keys and controller buttons", "Keyboard: arrows = D-pad, X/Space = A, Z = B, C = X, V = Y, Q = L, E = R, Enter = +, Backspace = -. "
                                                      "Controller: every button as its name or position says.")) { keybind_reset(); padbind_reset(); g_capture = -1; }
#ifdef _WIN32
  section("Mouse");
  toggle("Mouse moves the right stick", "mouse_right_stick", 0, "The mouse turns the camera while the game window has the focus. The I J K L keys work either way.");
  static const char* const mi[] = {"Normal", "Left / right inverted", "Up / down inverted", "Both inverted"};
  int inv = iv("mouse_invert", 0) & 3;
  if (choice_row("Mouse direction", mi, 4, &inv, "Turns the mouse direction around on the right stick.")) seti("mouse_invert", inv);
  int sens = (int)(fv("mouse_sensitivity", 1) * 100 + 0.5f);
  if (slider_row("Mouse sensitivity", &sens, 10, 500, 10, "%d%%", "How fast the mouse moves the right stick. 100% is the default.")) setf("mouse_sensitivity", sens / 100.0f);
#endif
  section("Shortcuts");
  info(C_MUTED, "Esc opens this menu (controller: View + Menu, or Share + Options). Pick a row, then press the new key: F1-F12, Insert, Delete, Home, End, Page Up/Down, Pause.");
  for (int a = 0; a < HOTKEY_N; a++) {
    int idx = HOTKEY_ROW + a; const char* k = hotkey_name(hotkey_vk(a));
    char v[64]; if (g_capture == idx) snprintf(v, sizeof v, "Press a key...  (%d)", (int)g_capture_left + 1); else snprintf(v, sizeof v, "%s", k ? k : "(none)");
    if (button_row(hotkey_label(a), a == 3 ? "Starts or stops a video recording (Windows only). The game stays at 1x while recording." : "A, Enter or a click: then press the new key. Esc cancels.", v, g_capture == idx ? C_ACCENT : 0))
      g_capture = g_capture == idx ? -1 : idx;
  }
  if (button_row("Reset shortcuts", "F3 screenshot, F4 FPS limit, F5 trace, F6 record, F7 full resolution capture, F8 fast-forward, F9 one Joy-Con, F10 normal speed, F11 fullscreen.")) { hotkey_reset(); g_capture = -1; }
}

static void tab_network(void) {
  info(C_MUTED, "Play with friends over ZeroTier, Hamachi, Radmin VPN, Tailscale or the same home network: one PC hosts and the "
                "others join it. In the game: Mario Party > Online.");
  if (toggle("Online", "online", 0, "Turning it on applies right away. Turning it off applies when the game restarts.")) online_on();
  static char host[64], nick[32]; static int role = -1;
  if (role < 0) { snprintf(host, sizeof host, "%s", ini_value("online_host", "")); role = !strcmp(host, "auto") ? 2 : *host ? 1 : 0;
                  if (role == 2) *host = 0;
                  snprintf(nick, sizeof nick, "%s", ini_value("nickname", "Player")); }
  section("Players on the network");
  { static char pn[16][32], pip[16][20]; static int ph[16]; static unsigned short pp[16];
    int np = lan_lobby_list(pn, pip, ph, pp, 16);
    if (!iv("online", 0)) info(C_MUTED, "Turn online on to see who is on the network.");
    else if (!np) info(C_MUTED, "Nobody else has the game open on the network yet.");
    for (int i = 0; i < np; i++) {
      /* host state: 1 hosts, 2 is on Automatic and hasn't decided yet (no server up), 0 waits */
      char l[96], v[64]; snprintf(l, sizeof l, "%s %s", ph[i] == 1 ? "Join" : "", pn[i]);
      snprintf(v, sizeof v, "%s  %s", ph[i] == 1 ? "hosting" : ph[i] == 2 ? "deciding (Automatic)" : "waiting", pip[i]);
      if (ph[i] == 1) { if (button_row(l, "Join this player's game.", v)) { snprintf(host, sizeof host, "%s", pip[i]); role = 1; ini_set_apply("online_host", host); seti("online_port", pp[i]); } }
      else info(C_LABEL, "%s   %s", pn[i], v);
    }
  }
  section("Connection");
  static const char* const rn[] = {"Automatic", "I host", "Join by IP"};
  static const int rv[] = {2, 0, 1};
  int rs = role == 2 ? 0 : role == 0 ? 1 : 2;
  if (choice_row("Who hosts", rn, 3, &rs,
                 "Automatic joins whoever already hosts on this network; if nobody does, the games pick one by themselves. With everyone on Automatic, just turn online on.")) {
    role = rv[rs];
    if (role == 2) { ini_set_apply("online_host", "auto"); lan_reach_check(); }
    else if (role == 0) { ini_set_apply("online_host", ""); if (iv("online", 0)) online_server_start(); }
    else ini_set_apply("online_host", host);
  }
  if (role == 1 && text_row("Host IP", host, sizeof host, "The host's IP on the virtual network (ZeroTier, Hamachi...).")) ini_set_apply("online_host", host);
  if (text_row("Nickname", nick, sizeof nick, "Your name in the game.")) ini_set_apply("nickname", *nick ? nick : "Player");
  section("Network adapter");
  static char labels[16][128], ips[16][20]; static int n = -1;
  if (n < 0) n = lan_menu_ifaces(labels, ips, 16);
  const char* names[17]; names[0] = "Automatic"; for (int i = 0; i < n; i++) names[i + 1] = labels[i];
  const char* cur = ini_value("lan_interface", ""); int sel = 0;
  for (int i = 0; i < n; i++) if (*cur && !strcmp(cur, ips[i])) sel = i + 1;
  if (choice_row("Adapter", names, n + 1, &sel,
                 "Automatic picks ZeroTier, Radmin, Hamachi or Tailscale, else the network with internet. Pick the virtual network's adapter if the PC has more than one."))
    ini_set_apply("lan_interface", sel ? ips[sel - 1] : "");
  if (button_row("Look for adapters again", "Use it after starting ZeroTier, Hamachi or another VPN.")) n = lan_menu_ifaces(labels, ips, 16);
  unsigned ip = lan_ip();
  info(C_MUTED, "In use: %s %s  %u.%u.%u.%u", lan_if_kind_name(), lan_if_name(), ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255);
  if (lan_off_host_net())
    info(C_DANGER, "This PC has no address on the host's network: the host can't reach you and the match drops. Join the same "
                   "network (ZeroTier...). In Docker or a VM, use the PC's network (docker run --network host).");
  static char peers[256]; static int peers_init;
  if (!peers_init) { snprintf(peers, sizeof peers, "%s", ini_value("lan_peers", "")); peers_init = 1; }
  if (text_row("Friends' IPs (optional)", peers, sizeof peers,
               "Comma separated. Only needed on networks without broadcast (Tailscale, WireGuard); applies when the game restarts.")) ini_set_apply("lan_peers", peers);
  if (lan_if_nobc() && !*peers) info(C_WARN, "This network doesn't carry broadcast: put a friend's IP above (one side is enough).");
  section("Status");
  bool on = iv("online", 0) != 0;
  info(on ? C_OK : C_DANGER, on ? "Online is on" : "Online is off");
  if (role == 2 && lan_auto_hosting()) info(C_OK, "Automatic: nobody was hosting on this network, so this game hosts");
  if (role == 0 || (role == 2 && lan_auto_hosting())) {
    info(C_TEXT, "You host. Your IP on the network: %u.%u.%u.%u", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255);
#ifdef _WIN32
    int fw = lan_firewall_state();
    if (fw == -2) lan_firewall_check();
    if (fw == 1) info(C_OK, "Windows Firewall lets the game in on public networks (ZeroTier is Public)");
    else if (fw < -1) info(C_MUTED, "Windows Firewall: checking...");
    else {
      info(C_DANGER, "%s", fw == 0 ? "Windows Firewall blocks the game on public networks, and ZeroTier is Public. Friends can't connect."
                                   : "Windows Firewall: couldn't read the rules.");
      if (button_row("Allow the game in the firewall", "Windows asks for administrator permission and replaces this game's rules with one that allows every network type."))
        lan_firewall_fix();
    }
#else
    info(C_MUTED, "With a firewall on (ufw, firewalld), allow the game or TCP port 47443 and UDP 3478, 10025, 10125 and 47450.");
#endif
  } else {
    if (role == 2) info(C_OK, "Automatic: you join whoever hosts on this network (or host, if nobody does)");
    else if (*host) info(C_OK, "You join: %s", host);
    else info(C_DANGER, "Pick a host from the list or type its IP");
    char rip[20] = ""; unsigned short rp = 0; int st = lan_reach_state(rip, &rp);
    if (st == 1) info(C_OK, "The host's server answers (%s:%u)", rip, rp);
    else if (st == 0 && strcmp(rip, "0.0.0.0")) info(C_DANGER, "The host (%s:%u) doesn't answer: is their game open, with online on and hosting? Does their firewall allow public networks?", rip, rp);
    else if (st == 0) info(C_DANGER, "No host showed up on the network: is the host's game open, with online on?");
    else if (st == -1) info(C_MUTED, "Testing the connection to the host...");
    if (st != -1 && on && button_row("Test the connection to the host", "Asks the host's server for an answer.")) lan_reach_check();
  }
}

static void tab_about(void) {
  info(C_TEXT, "OpenJamboree: Super Mario Party Jamboree recompiled for PC from your own copy of the game.");
  info(C_MUTED, "Made with SwitchRecomp by MZ Labs (AGPL v3). Original port: drewkellar/OpenJamboree. Menu: Dear ImGui.");
  info(C_MUTED, "No game files, keys or firmware come with it: everything comes from your dump.");
}

static const char* const TABS[] = {"Game", "Graphics", "Audio", "Controls", "Network", "About"};
static void (*const TAB_FN[])(void) = {tab_game, tab_graphics, tab_audio, tab_controls, tab_network, tab_about};
enum { NTABS = 6, T_CONTROLS = 3 };

/* ---------------------------------------------------------------- frame */
/* SWR_MENU_TEST=<tab>[:row] (game, graphics, audio, controls, network, about): tests open the menu on that tab, focus
   that row and, 60 frames later, save what the window shows to captures/menu_<tab>.ppm (works with SWR_BACKGROUND=1,
   where nothing is on screen) */
static char g_test_tab[32]; static int g_test_frames = -1;
static void test_shot(int w, int h) {
  if (g_test_frames < 0 || ++g_test_frames != 60) return;
  unsigned char* px = (unsigned char*)malloc((size_t)w * h * 3); if (!px) return;
  glPixelStorei(GL_PACK_ALIGNMENT, 1); glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px);
  char p[96]; plat_mkdir("captures"); snprintf(p, sizeof p, "captures/menu_%s.ppm", g_test_tab);
  FILE* f = fopen(p, "wb");
  if (f) { fprintf(f, "P6\n%d %d\n255\n", w, h); for (int y = h - 1; y >= 0; y--) fwrite(px + (size_t)y * w * 3, 1, (size_t)w * 3, f); fclose(f); }
  free(px);
}

/* kind -1: label is a controller button (PAD_NAMES index as text) drawn for the controller in use */
static void hint(int kind, const char* label, int dir, const char* text) {
  float h = ImGui::GetFrameHeight() * 0.85f;
  if (kind < 0) pad_glyph(atoi(label), pad_kind(), h); else glyph(kind, label, dir, h);
  ImGui::SameLine(0, 6 * g_scale);
  if (!*text) return;   /* a key paired with the next one (Q E, LB RB) */
  ImGui::AlignTextToFramePadding(); ImGui::TextColored(col4(C_MUTED), "%s", text); ImGui::SameLine(0, 22 * g_scale);
}

static void tab_strip(float w) {
  float s = g_scale, h = ImGui::GetFrameHeight() * 1.1f, gh = ImGui::GetFrameHeight() * 0.85f;
  ImDrawList* d = ImGui::GetWindowDrawList();
  ImGui::PushFont(g_bold, 0.0f);
  float total = 0; for (int i = 0; i < NTABS; i++) total += ImGui::CalcTextSize(TABS[i]).x + 36 * s + 6 * s;
  float side = g_pad_hints ? gh * 1.5f : gh;   /* LB/RB or Q/E on each end */
  float x = ImGui::GetCursorScreenPos().x + (w - total - 2 * (side + 14 * s)) * 0.5f, y = ImGui::GetCursorScreenPos().y;
  ImGui::SetCursorScreenPos(ImVec2(x, y + (h - gh) * 0.5f));
  if (g_pad_hints) pad_glyph(4, pad_kind(), gh); else glyph(5, "Q", -1, gh);
  x += side + 14 * s;
  for (int i = 0; i < NTABS; i++) {
    ImVec2 ts = ImGui::CalcTextSize(TABS[i]); float tw = ts.x + 36 * s;
    ImGui::SetCursorScreenPos(ImVec2(x, y));
    ImGui::PushID(100 + i);
    if (ImGui::InvisibleButton("##tab", ImVec2(tw, h))) { if (g_tab != i) { g_tab = i; g_sel = 0; g_moved = true; } }
    bool hov = ImGui::IsItemHovered();
    ImGui::PopID();
    if (i == g_tab) d->AddRectFilled(ImVec2(x, y), ImVec2(x + tw, y + h), C_ACCENT, h * 0.5f);
    else if (hov) d->AddRectFilled(ImVec2(x, y), ImVec2(x + tw, y + h), C_HOVER, h * 0.5f);
    d->AddText(ImVec2(x + 18 * s, y + (h - ts.y) * 0.5f), i == g_tab ? C_ON_ACCENT : hov ? C_TEXT : C_LABEL, TABS[i]);
    x += tw + 6 * s;
  }
  ImGui::PopFont();
  ImGui::SetCursorScreenPos(ImVec2(x + 8 * s, y + (h - gh) * 0.5f));
  if (g_pad_hints) pad_glyph(5, pad_kind(), gh); else glyph(5, "E", -1, gh);
  ImGui::SetCursorScreenPos(ImVec2(ImGui::GetWindowPos().x + ImGui::GetStyle().WindowPadding.x, y + h));
  ImGui::Dummy(ImVec2(0, 8 * s));
}

extern "C" void menu_draw_gl(void) {
  if (g_test_frames < 0 && !g_test_tab[0]) {
    const char* e = getenv("SWR_MENU_TEST"); snprintf(g_test_tab, sizeof g_test_tab, "%s", e && *e ? e : "-");
    if (e && *e) {
      g_test_frames = 0; set_open(1);
      const char* k = getenv("SWR_MENU_PAD"); if (k && *k) { g_test_pad = atoi(k); g_pad_hints = true; }
      char* c = strchr(g_test_tab, ':'); if (c) { g_sel = atoi(c + 1); *c = 0; }
      for (int i = 0; i < NTABS; i++) { char t[16]; snprintf(t, sizeof t, "%s", TABS[i]); for (char* q = t; *q; q++) *q = (char)(*q | 0x20);
                                        if (!strcmp(t, g_test_tab)) g_tab = i; }
    }
  }
  if (!g_open && !g_ready) return;
  int w, h; backend_window_size(&w, &h);
  if (!g_ready) setup(h);
  drain();
  if (!g_open) {   /* closed: nothing stays half-done for the next time it opens */
    g_capture = -1; g_quit_ask = false; g_pad_now = 0;
    if (GImGui->ActiveId) ImGui::ClearActiveID();
    if (GImGui->OpenPopupStack.Size) ImGui::ClosePopupToLevel(0, false);
    return;
  }
  ImGuiIO& io = ImGui::GetIO();
  io.DisplaySize = ImVec2((float)w, (float)h);
  static std::chrono::steady_clock::time_point last; static bool have_last; auto now = std::chrono::steady_clock::now();
  io.DeltaTime = have_last ? std::chrono::duration<float>(now - last).count() : 1.0f / 60; if (io.DeltaTime <= 0) io.DeltaTime = 1.0f / 60;
  if (io.DeltaTime > 0.25f) io.DeltaTime = 0.25f;
  last = now; have_last = true;
  pad_repeat(io.DeltaTime);
  { static int was = -1; if (g_capture != was) { was = g_capture; g_capture_left = 6; }
    else if (g_capture >= 0 && (g_capture_left -= io.DeltaTime) <= 0) g_capture = -1; }
  bool end_typing = false;
  if (io.WantTextInput) { end_typing = g_nav.back || g_nav.accept; g_nav = Nav(); }   /* typing: B or A leaves the text box, nothing else moves */

  /* B / back: cancel a key change, then the quit question, then close the menu */
  if (g_nav.back) {
    if (g_capture >= 0) g_capture = -1;
    else if (!g_quit_ask) { set_open(0); g_nav = Nav(); }
  }
  if (g_capture >= 0) { bool b = g_nav.back; g_nav = Nav(); g_nav.back = b; }   /* waiting for a key: the pad only cancels */
  Nav quit_nav = g_nav;
  if (g_quit_ask) g_nav = Nav();
  if (g_nav.prev_tab || g_nav.next_tab) { g_tab = (g_tab + (g_nav.next_tab ? 1 : NTABS - 1)) % NTABS; g_sel = 0; g_moved = true; g_capture = -1; }
  else g_moved = g_test_frames >= 0 && g_test_frames < 3;   /* a test's row starts in view */
  if (g_nrows > 0 && (g_nav.up || g_nav.down)) { g_sel = (g_sel + (g_nav.down ? 1 : g_nrows - 1)) % g_nrows; g_moved = true; }

  ImGui_ImplOpenGL3_NewFrame();
  ImGui::NewFrame();
  if (end_typing) ImGui::ClearActiveID();
  ImGui::PushFont(g_font, 0.0f);
  float s = g_scale;
  ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), io.DisplaySize, IM_COL32(4, 5, 12, 165));   /* dim the game */
  float pw = fminf(io.DisplaySize.x * 0.94f, fmaxf(io.DisplaySize.x * 0.68f, 1000 * s)),
        ph = fminf(io.DisplaySize.y * 0.94f, fmaxf(io.DisplaySize.y * 0.80f, 660 * s));
  g_rowh = ImGui::GetFontSize() * 2.15f; g_valw = pw * 0.40f;
  ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(pw, ph), ImGuiCond_Always);
  ImGui::Begin("OpenJamboree", NULL, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                     ImGuiWindowFlags_NoScrollWithMouse);
  float cw = ImGui::GetContentRegionAvail().x;
  /* header: title, and what the menu is */
  ImGui::PushFont(g_title, g_title->LegacySize); ImGui::TextUnformatted("OpenJamboree"); ImGui::PopFont();
  ImGui::SameLine(); ImGui::SetCursorPosY(ImGui::GetCursorPosY() + g_title->LegacySize * 0.28f);
  ImGui::TextColored(col4(C_MUTED), "  Paused");
  ImGui::Dummy(ImVec2(0, 6 * s));
  tab_strip(cw);
  { ImVec2 p = ImGui::GetCursorScreenPos(); ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x - 30 * s, p.y), ImVec2(p.x + cw + 30 * s, p.y), C_LINE); }
  ImGui::Dummy(ImVec2(0, 10 * s));

  /* body: the tab's rows, scrolling above the footer */
  float footer = ImGui::GetFontSize() * 2.6f + ImGui::GetFrameHeight() + 22 * s;
  g_row = 0; g_help = NULL;
  char id[16]; snprintf(id, sizeof id, "body%d", g_tab);
  ImGui::BeginChild(id, ImVec2(0, -footer));
  TAB_FN[g_tab]();
  ImGui::EndChild();
  g_nrows = g_row;
  if (g_sel >= g_nrows) g_sel = g_nrows > 0 ? g_nrows - 1 : 0;
  if (g_tab != T_CONTROLS) g_capture = -1;   /* typing in another tab must not change a key */

  /* footer: the focused row's description, then the buttons that drive the menu */
  { ImVec2 p = ImGui::GetCursorScreenPos(); ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x - 30 * s, p.y), ImVec2(p.x + cw + 30 * s, p.y), C_LINE); }
  ImGui::Dummy(ImVec2(0, 10 * s));
  float fy = ImGui::GetCursorPosY();
  ImGui::PushTextWrapPos(cw);
  ImGui::TextColored(col4(C_LABEL), "%s", g_help ? g_help : "");
  ImGui::PopTextWrapPos();
  ImGui::SetCursorPosY(fy + ImGui::GetFontSize() * 2.6f);
  if (g_pad_hints) {
    hint(-1, "4", -1, ""); hint(-1, "5", -1, "Tab"); hint(3, NULL, -1, "Move"); hint(3, NULL, 3, "Change"); hint(-1, "0", -1, "Select"); hint(-1, "1", -1, "Close");
  } else {
    hint(5, "Q", -1, ""); hint(5, "E", -1, "Tab"); hint(5, "Arrows", -1, "Move and change"); hint(5, "Enter", -1, "Select"); hint(5, "Esc", -1, "Close");
  }
  ImGui::NewLine();

  /* quit question */
  if (g_quit_ask && !ImGui::IsPopupOpen("##quit")) ImGui::OpenPopup("##quit");
  ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  if (ImGui::BeginPopupModal("##quit", NULL, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove)) {
    static int pick;   /* 0 = Cancel, 1 = Quit */
    if (ImGui::IsWindowAppearing()) pick = 0;
    if (quit_nav.left || quit_nav.right || quit_nav.up || quit_nav.down) pick ^= 1;
    ImGui::PushFont(g_title, g_title->LegacySize); ImGui::TextUnformatted("Quit the game?"); ImGui::PopFont();
    ImGui::TextColored(col4(C_LABEL), "Anything the game hasn't saved is lost.");
    ImGui::Dummy(ImVec2(0, 12 * s));
    ImVec2 bs(200 * s, ImGui::GetFrameHeight() * 1.25f);
    bool cancel = quit_nav.back, quit = false;
    for (int i = 0; i < 2; i++) {
      if (i) ImGui::SameLine(0, 12 * s);
      bool sel = pick == i;
      ImGui::PushStyleColor(ImGuiCol_Button, sel ? col4(i ? C_DANGER : C_ACCENT) : col4(C_TRACK));
      ImGui::PushStyleColor(ImGuiCol_ButtonHovered, col4(i ? C_DANGER : C_ACCENT));
      ImGui::PushStyleColor(ImGuiCol_Text, sel ? col4(C_ON_ACCENT) : col4(C_TEXT));
      ImGui::PushFont(g_bold, 0.0f);
      if (ImGui::Button(i ? "Quit" : "Cancel", bs)) { if (i) quit = true; else cancel = true; }
      if (ImGui::IsItemHovered() && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0)) pick = i;
      ImGui::PopFont(); ImGui::PopStyleColor(3);
    }
    if (quit_nav.accept) { if (pick) quit = true; else cancel = true; }
    if (quit) backend_request_quit();
    if (cancel) { g_quit_ask = false; ImGui::CloseCurrentPopup(); }
    ImGui::EndPopup();
  }
  ImGui::End();
  ImGui::PopFont();
  ImGui::Render();

  /* draw on the window's own framebuffer, over the finished game frame */
  typedef void (APIENTRY *BindFB)(unsigned, unsigned);
  static BindFB bind = (BindFB)backend_gl_proc("glBindFramebuffer");
  if (bind) bind(0x8D40 /* GL_FRAMEBUFFER */, 0);
  glViewport(0, 0, w, h);
  ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
  test_shot(w, h);
}
