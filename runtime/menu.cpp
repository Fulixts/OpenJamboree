/* OpenJamboree in-game menu: Esc (or View+Menu on an Xbox pad) opens it over the game.
   Dear ImGui (MIT, runtime/imgui) drawn with its OpenGL 3 backend on the GL thread, right before SwapBuffers
   (backend_win32.c and backend_x11.c: backend_gl_swap). The window thread and the game thread only push input events into a small
   locked queue; everything ImGui runs on the GL thread. Settings go through ini_set_apply (main.c), the same path as
   editing the .ini, so the menu and the file always agree.
   While the menu is open the game gets no keyboard, mouse or pad input (backend_win32.c: UI_BLOCK). */
#include "imgui/imgui.h"
#include "imgui/imgui_impl_opengl3.h"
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
extern char g_exename[], g_exedir[];
}

/* ---------------------------------------------------------------- input queue (any thread -> GL thread) */
enum { EV_KEY, EV_CHAR, EV_MOUSE_POS, EV_MOUSE_BTN, EV_WHEEL, EV_PAD };
struct Ev { int type, a, b; float f; };
static Ev g_q[256]; static int g_qn;
static volatile LONG g_open, g_closing_esc;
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

static int g_capture = -1;   /* Controles tab: the button whose "Trocar" waits for the next key */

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
  if (vk == VK_ESCAPE) { if (down) menu_toggle(); return; }
  push(EV_KEY, vk, down, 0);
}
extern "C" void menu_char(unsigned c) { push(EV_CHAR, (int)c, 0, 0); }
extern "C" void menu_mouse_pos(int x, int y) { push(EV_MOUSE_POS, x, y, 0); }
extern "C" void menu_mouse_button(int b, int down) { push(EV_MOUSE_BTN, b, down, 0); }
extern "C" void menu_wheel(float d) { push(EV_WHEEL, 0, 0, d); }

/* game thread (video_poll): XInput buttons of the first pad, raw xinput bits. View+Menu together toggles the menu */
extern "C" void menu_pad(unsigned buttons, int connected) {
  static unsigned prev; static int combo;
  if (!connected) { prev = 0; return; }
  int both = (buttons & 0x0030) == 0x0030;
  if (both && !combo) menu_toggle();
  combo = both;
  if (g_open && buttons != prev) push(EV_PAD, (int)buttons, (int)prev, 0);
  prev = buttons;
}

/* ---------------------------------------------------------------- settings helpers */
static int iv(const char* k, int def) { char d[16]; snprintf(d, sizeof d, "%d", def); return atoi(ini_value(k, d)); }
static float fv(const char* k, float def) { char d[16]; snprintf(d, sizeof d, "%g", def); return (float)atof(ini_value(k, d)); }
static void seti(const char* k, int v) { char s[16]; snprintf(s, sizeof s, "%d", v); ini_set_apply(k, s); }
static void setf(const char* k, float v) { char s[16]; snprintf(s, sizeof s, "%.2f", v); ini_set_apply(k, s); }

static bool toggle(const char* label, const char* key, int def, const char* help) {
  bool on = iv(key, def) != 0;
  if (ImGui::Checkbox(label, &on)) { seti(key, on ? 1 : 0); }
  if (help && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", help);
  return on;
}

static void combo(const char* label, const char* key, const char* const* names, const char* const* values, int n, const char* def) {
  const char* cur = ini_value(key, def); int sel = 0;
  for (int i = 0; i < n; i++) if (!strcmp(cur, values[i]) || atof(cur) == atof(values[i]) && values[i][0] >= '0' && values[i][0] <= '9') { sel = i; break; }
  if (ImGui::BeginCombo(label, names[sel])) {
    for (int i = 0; i < n; i++) { bool s = i == sel; if (ImGui::Selectable(names[i], s)) ini_set_apply(key, values[i]); if (s) ImGui::SetItemDefaultFocus(); }
    ImGui::EndCombo();
  }
}

/* ---------------------------------------------------------------- the menu */
static bool g_ready, g_quit_ask;
static float g_scale = 1;

static void setup(int h) {
  IMGUI_CHECKVERSION(); ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = NULL; io.LogFilename = NULL;
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
  io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
  g_scale = h >= 2000 ? 2.0f : h >= 1400 ? 1.5f : h >= 1000 ? 1.25f : 1.0f;
  /* Segoe UI from Windows, else a common Linux sans font (Latin-1: accents for Portuguese), else the built-in font */
  char font[512] = "";
#ifdef _WIN32
  GetWindowsDirectoryA(font, MAX_PATH); strcat(font, "\\Fonts\\segoeui.ttf");
  if (GetFileAttributesA(font) == INVALID_FILE_ATTRIBUTES) *font = 0;
#else
  static const char* const fonts[] = {"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "/usr/share/fonts/TTF/DejaVuSans.ttf",
    "/usr/share/fonts/dejavu/DejaVuSans.ttf", "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf",
    "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf", "/usr/share/fonts/noto/NotoSans-Regular.ttf",
    "/usr/share/fonts/google-noto/NotoSans-Regular.ttf", "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
    "/usr/share/fonts/liberation-sans/LiberationSans-Regular.ttf", "/usr/share/fonts/TTF/LiberationSans-Regular.ttf"};
  for (const char* f : fonts) { FILE* t = fopen(f, "rb"); if (t) { fclose(t); snprintf(font, sizeof font, "%s", f); break; } }
#endif
  if (*font) io.Fonts->AddFontFromFileTTF(font, 19.0f * g_scale);
  else { ImFontConfig c; c.SizePixels = 13.0f * g_scale; io.Fonts->AddFontDefault(&c); }
  ImGui::StyleColorsDark();
  ImGuiStyle& st = ImGui::GetStyle();
  st.WindowRounding = 10; st.FrameRounding = 6; st.GrabRounding = 6; st.TabRounding = 6; st.WindowPadding = ImVec2(18, 16);
  st.ItemSpacing = ImVec2(10, 9); st.FramePadding = ImVec2(10, 6);
  ImVec4* c = st.Colors;
  c[ImGuiCol_WindowBg] = ImVec4(0.07f, 0.08f, 0.12f, 0.96f);
  c[ImGuiCol_TitleBgActive] = c[ImGuiCol_TitleBg] = ImVec4(0.80f, 0.14f, 0.16f, 1.0f);
  c[ImGuiCol_Tab] = ImVec4(0.18f, 0.20f, 0.28f, 1); c[ImGuiCol_TabSelected] = ImVec4(0.80f, 0.14f, 0.16f, 1); c[ImGuiCol_TabHovered] = ImVec4(0.92f, 0.30f, 0.30f, 1);
  c[ImGuiCol_Button] = ImVec4(0.20f, 0.23f, 0.32f, 1); c[ImGuiCol_ButtonHovered] = ImVec4(0.92f, 0.30f, 0.30f, 1); c[ImGuiCol_ButtonActive] = ImVec4(0.70f, 0.10f, 0.12f, 1);
  c[ImGuiCol_CheckMark] = ImVec4(1.0f, 0.82f, 0.20f, 1); c[ImGuiCol_SliderGrab] = ImVec4(1.0f, 0.82f, 0.20f, 1);
  c[ImGuiCol_FrameBg] = ImVec4(0.14f, 0.16f, 0.22f, 1); c[ImGuiCol_Header] = ImVec4(0.80f, 0.14f, 0.16f, 0.6f);
  st.ScaleAllSizes(g_scale);
  ImGui_ImplOpenGL3_Init("#version 430");
  g_ready = true;
}

static void drain(void) {
  ImGuiIO& io = ImGui::GetIO();
  q_lock();
  for (int i = 0; i < g_qn; i++) {
    Ev& e = g_q[i];
    switch (e.type) {
      case EV_KEY: { if (g_capture >= 0 && e.b) { if (keybind_set(g_capture, e.a)) g_capture = -1; break; }   /* the press is the answer, not
                                                                       navigation; releases still reach ImGui so no key stays held there */
        ImGuiKey k = vk_to_key(e.a); if (k != ImGuiKey_None) io.AddKeyEvent(k, e.b != 0);
        if (e.a == VK_CONTROL) io.AddKeyEvent(ImGuiMod_Ctrl, e.b != 0); if (e.a == VK_SHIFT) io.AddKeyEvent(ImGuiMod_Shift, e.b != 0); break; }
      case EV_CHAR: io.AddInputCharacter((unsigned)e.a); break;
      case EV_MOUSE_POS: io.AddMousePosEvent((float)e.a, (float)e.b); break;
      case EV_MOUSE_BTN: io.AddMouseButtonEvent(e.a, e.b != 0); break;
      case EV_WHEEL: io.AddMouseWheelEvent(0, e.f); break;
      case EV_PAD: {
        static const struct { unsigned bit; ImGuiKey key; } map[] = {
          {0x0001, ImGuiKey_GamepadDpadUp}, {0x0002, ImGuiKey_GamepadDpadDown}, {0x0004, ImGuiKey_GamepadDpadLeft}, {0x0008, ImGuiKey_GamepadDpadRight},
          {0x1000, ImGuiKey_GamepadFaceDown}, {0x2000, ImGuiKey_GamepadFaceRight}, {0x4000, ImGuiKey_GamepadFaceLeft}, {0x8000, ImGuiKey_GamepadFaceUp},
          {0x0100, ImGuiKey_GamepadL1}, {0x0200, ImGuiKey_GamepadR1}};
        unsigned now = (unsigned)e.a, was = (unsigned)e.b;
        for (auto& m : map) if ((now ^ was) & m.bit) io.AddKeyEvent(m.key, (now & m.bit) != 0);
        /* B on the pad closes the menu like Esc, when nothing inside wants it */
        if ((now & 0x2000) && !(was & 0x2000) && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup)) set_open(0);
        break; }
    }
  }
  g_qn = 0;
  q_unlock();
}

static void tab_game(void) {
  if (ImGui::Button("Continuar jogando", ImVec2(-1, 0))) set_open(0);
  ImGui::Spacing();
  bool fs = backend_is_fullscreen() != 0;
  if (ImGui::Checkbox("Tela cheia", &fs)) { backend_request_fullscreen(fs ? 1 : 0); seti("fullscreen", fs ? 1 : 0); }
  toggle("Pular o vídeo de abertura", "skip_intro", 1, "Toca só 1 segundo da abertura de 3 minutos. Vale no próximo início.");
  static const char* const ln[] = {"Português (Brasil)", "English (US)", "English (UK)", "Español (Latinoamérica)", "Español", "Français", "Deutsch", "Italiano", "日本語"};
  static const char* const lv[] = {"17", "1", "12", "14", "5", "2", "3", "4", "0"};
  combo("Idioma do jogo", "language", ln, lv, 9, "1");
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("Vale no próximo início.");
  ImGui::TextDisabled("Opções marcadas \"próximo início\" pedem fechar e abrir o jogo.");
}

static void tab_audio(void) {
  ImGui::Text("Volume do jogo");
  int vol = iv("volume", 100);
  ImGui::SetNextItemWidth(-1);
  if (ImGui::SliderInt("##volume", &vol, 0, 100, "%d%%")) seti("volume", vol);
  ImGui::TextDisabled("Muda na hora. Arraste ou clique com Ctrl para digitar o valor.");
}

static void tab_graphics(void) {
  ImGui::SeparatorText("Qualidade da imagem");
  static const char* const dn[] = {"Modo TV: 1080p (mais nítido)", "Modo portátil: 720p (mais leve)"};
  static const char* const dv[] = {"1", "0"};
  combo("Modo do console", "docked", dn, dv, 2, "1");
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("O jogo desenha em 1080p no modo TV e em 720p no portátil. Vale no próximo início.");
  static const char* const rn[] = {"50% (mais rápido)", "75%", "100% (nativo)", "150%", "200%", "300%", "400%"};
  static const char* const rv[] = {"0.5", "0.75", "1", "1.5", "2", "3", "4"};
  combo("Resolução interna", "resolution", rn, rv, 7, "1");
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("Resolução do 3D em relação à do console. Muda na hora.");
  toggle("Resolução dinâmica", "dynamic_resolution", 0, "Baixa a resolução sozinho quando a placa de vídeo não dá conta, para manter os 60 FPS.");
  if (iv("dynamic_resolution", 0)) {
    float m = fv("dynamic_resolution_min", 0.6f) * 100;
    if (ImGui::SliderFloat("Resolução mínima", &m, 25, 100, "%.0f%%")) setf("dynamic_resolution_min", m / 100);
  }
  ImGui::TextDisabled("1080p x 150%% = 1620p, x 200%% = 4K. Placas como a RTX 3060 aguentam 150%% a 200%%.");
  toggle("Sombras", "shadows", 1, "Desligar ganha FPS em placas fracas.");
  ImGui::SeparatorText("Carregamento");
  toggle("Guardar texturas convertidas no disco", "texture_cache", 1,
         "Deixa as telas de carregamento bem mais curtas a partir da segunda vez. Vale no próximo início.");
  ImGui::SeparatorText("Fluidez");
  bool lim = iv("fps_limit", 1) == 1;
  if (ImGui::Checkbox("Travar em 60 FPS (como no console)", &lim)) seti("fps_limit", lim ? 1 : 0);
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("O jogo roda em 60. Destravar não deixa o jogo mais rápido, só gasta mais a placa.");
  toggle("V-Sync forçado", "forced_vsync", 0, "Tira o tearing, mas pode derrubar o FPS em PCs lentos.");
  toggle("Compilar shaders em segundo plano", "shader_thread", 1, "Evita travadinhas quando aparece um efeito novo.");
}

/* a Switch button drawn as a small icon, no image files: kind 0 round face button, 1 shoulder, 2 small round (+ -),
   3 d-pad with one arm lit, 4 stick (L or R) with an arrow (dir 0 up, 1 down, 2 left, 3 right; -1 = click) */
static void glyph(int kind, const char* label, int dir) {
  float h = ImGui::GetFrameHeight(), w = kind == 1 ? h * 1.6f : h;
  ImVec2 p = ImGui::GetCursorScreenPos(), c(p.x + w * 0.5f, p.y + h * 0.5f);
  ImDrawList* d = ImGui::GetWindowDrawList();
  const ImU32 fill = IM_COL32(40, 44, 58, 255), edge = IM_COL32(200, 205, 220, 255), lit = IM_COL32(255, 209, 51, 255), txt = IM_COL32(255, 255, 255, 255);
  float r = h * 0.45f;
  if (kind == 0 || kind == 2 || kind == 4) { d->AddCircleFilled(c, kind == 2 ? r * 0.8f : r, fill); d->AddCircle(c, kind == 2 ? r * 0.8f : r, edge, 0, 1.5f); }
  if (kind == 1) { d->AddRectFilled(ImVec2(p.x, p.y + h * 0.1f), ImVec2(p.x + w, p.y + h * 0.9f), fill, h * 0.3f); d->AddRect(ImVec2(p.x, p.y + h * 0.1f), ImVec2(p.x + w, p.y + h * 0.9f), edge, h * 0.3f, 0, 1.5f); }
  if (kind == 3) {
    float a = h * 0.16f, b = r;
    const ImVec2 arm[4][2] = {{ImVec2(c.x - a, c.y - b), ImVec2(c.x + a, c.y - a)}, {ImVec2(c.x - a, c.y + a), ImVec2(c.x + a, c.y + b)},
                              {ImVec2(c.x - b, c.y - a), ImVec2(c.x - a, c.y + a)}, {ImVec2(c.x + a, c.y - a), ImVec2(c.x + b, c.y + a)}};
    d->AddRectFilled(ImVec2(c.x - a, c.y - a), ImVec2(c.x + a, c.y + a), fill);
    for (int i = 0; i < 4; i++) d->AddRectFilled(arm[i][0], arm[i][1], i == dir ? lit : fill, 2);
    d->AddRect(ImVec2(c.x - a, c.y - b), ImVec2(c.x + a, c.y + b), edge, 2); d->AddRect(ImVec2(c.x - b, c.y - a), ImVec2(c.x + b, c.y + a), edge, 2);
  } else if (kind == 4 && dir >= 0) {
    static const float dx[4] = {0, 0, -1, 1}, dy[4] = {-1, 1, 0, 0};
    float t = r * 0.95f, s2 = r * 0.35f, x = c.x + dx[dir] * t, y = c.y + dy[dir] * t;   /* arrow tip on the rim */
    d->AddTriangleFilled(ImVec2(x, y), ImVec2(x - dx[dir] * s2 - dy[dir] * s2, y - dy[dir] * s2 - dx[dir] * s2),
                         ImVec2(x - dx[dir] * s2 + dy[dir] * s2, y - dy[dir] * s2 + dx[dir] * s2), lit);
  } else if (kind == 4) d->AddCircle(c, r * 0.6f, lit, 0, 2);   /* click: a pressed ring */
  if (label && kind != 3) { ImVec2 ts = ImGui::CalcTextSize(label); d->AddText(ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), txt, label); }
  ImGui::Dummy(ImVec2(w, h));
}

static void tab_controls(void) {
  static const char* const pn[] = {"Pelo nome (A do Xbox = A)", "Pela posição (como no Switch)"};
  static const char* const pv[] = {"0", "1"};
  combo("Botões do controle", "pad_buttons", pn, pv, 2, "0");
  ImGui::SeparatorText("Teclado");
  /* same order as INI_KEYS in main.c */
  static const struct { int kind; const char* label; int dir; const char* name; } b[] = {
    {0, "A", -1, "A"}, {0, "B", -1, "B"}, {0, "X", -1, "X"}, {0, "Y", -1, "Y"}, {1, "L", -1, "L"}, {1, "R", -1, "R"},
    {1, "ZL", -1, "ZL"}, {1, "ZR", -1, "ZR"}, {2, "+", -1, "+ (Start)"}, {2, "-", -1, "- (Select)"},
    {3, NULL, 0, "Direcional: cima"}, {3, NULL, 1, "Direcional: baixo"}, {3, NULL, 2, "Direcional: esquerda"}, {3, NULL, 3, "Direcional: direita"},
    {4, "L", 0, "Analógico esquerdo: cima"}, {4, "L", 1, "Analógico esquerdo: baixo"}, {4, "L", 2, "Analógico esquerdo: esquerda"}, {4, "L", 3, "Analógico esquerdo: direita"},
    {4, "R", 0, "Analógico direito: cima"}, {4, "R", 1, "Analógico direito: baixo"}, {4, "R", 2, "Analógico direito: esquerda"}, {4, "R", 3, "Analógico direito: direita"},
    {4, "L", -1, "Clique do analógico esquerdo"}, {4, "R", -1, "Clique do analógico direito"}};
  int n = keybind_count(); if (n > (int)(sizeof b / sizeof b[0])) n = (int)(sizeof b / sizeof b[0]);
  if (ImGui::BeginTable("keys", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
    ImGui::TableSetupColumn("Botão", ImGuiTableColumnFlags_WidthStretch, 3);
    ImGui::TableSetupColumn("Tecla", ImGuiTableColumnFlags_WidthStretch, 2);
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableHeadersRow();
    for (int i = 0; i < n; i++) {
      ImGui::PushID(i); ImGui::TableNextRow();
      ImGui::TableNextColumn(); glyph(b[i].kind, b[i].label, b[i].dir); ImGui::SameLine(); ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(b[i].name);
      ImGui::TableNextColumn(); ImGui::AlignTextToFramePadding();
      if (g_capture == i) ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.2f, 1), "aperte uma tecla...");
      else { const char* k = keybind_get(i); ImGui::TextUnformatted(*k ? k : "(nenhuma)"); }
      ImGui::TableNextColumn();
      if (ImGui::Button(g_capture == i ? "Cancelar" : "Trocar")) g_capture = g_capture == i ? -1 : i;
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  if (ImGui::Button("Voltar às teclas padrão")) { keybind_reset(); g_capture = -1; }
  ImGui::TextDisabled("Vale na hora. Letras, números, setas, Espaço, Enter, Backspace, Tab, Shift, Ctrl e Alt.");
  ImGui::SeparatorText("Atalhos");
  ImGui::TextWrapped("Esc = este menu (no controle: View + Menu)   F3 = captura de tela   F6 = gravar vídeo   F7 = print em resolução cheia\n"
                     "F8 = acelerar o jogo (1x, 2x, 4x)   F9 = um Joy-Con só (minijogos de movimento)   F11 = tela cheia");
}

static void colored_wrapped(const ImVec4& c, const char* fmt, ...) {
  ImGui::PushStyleColor(ImGuiCol_Text, c); va_list a; va_start(a, fmt); ImGui::TextWrappedV(fmt, a); va_end(a); ImGui::PopStyleColor();
}

static void tab_network(void) {
  ImGui::TextWrapped("Jogue com amigos pela ZeroTier, Hamachi, Radmin VPN, Tailscale ou na mesma rede de casa: um PC hospeda "
                     "e os outros entram nele. No jogo: Mario Party > Todo o mundo.");
  if (toggle("Online ligado", "online", 0, "Ligar vale na hora. Desligar vale ao reabrir o jogo.")) online_on();
  static char host[64], nick[32]; static int role = -1;
  if (role < 0) { snprintf(host, sizeof host, "%s", ini_value("online_host", "")); role = !strcmp(host, "auto") ? 2 : *host ? 1 : 0;
                  if (role == 2) *host = 0;
                  snprintf(nick, sizeof nick, "%s", ini_value("nickname", "Player")); }
  ImGui::SeparatorText("Jogadores na rede");
  { static char pn[16][32], pip[16][20]; static int ph[16]; static unsigned short pp[16];
    int np = lan_lobby_list(pn, pip, ph, pp, 16);
    if (!iv("online", 0)) ImGui::TextDisabled("Ligue o online para ver quem está na rede.");
    else if (!np) ImGui::TextDisabled("Ninguém mais com o jogo aberto na rede ainda.");
    for (int i = 0; i < np; i++) {
      ImGui::PushID(i);
      ImGui::Text("%s  %s  (%s)", pn[i], ph[i] ? "hospedando" : "esperando", pip[i]);
      if (ph[i]) { ImGui::SameLine(); if (ImGui::SmallButton("Entrar")) { snprintf(host, sizeof host, "%s", pip[i]); role = 1; ini_set_apply("online_host", host); seti("online_port", pp[i]); } }
      ImGui::PopID();
    }
  }
  ImGui::SeparatorText("Quem hospeda");
  if (ImGui::RadioButton("Automático", &role, 2)) { ini_set_apply("online_host", "auto"); lan_reach_check(); }
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("Entra no jogo de quem já hospeda nesta rede; se ninguém hospeda, os jogos escolhem um sozinhos. Todos no Automático: é só ligar o online.");
  ImGui::SameLine();
  if (ImGui::RadioButton("Eu hospedo", &role, 0)) { ini_set_apply("online_host", ""); if (iv("online", 0)) online_server_start(); }
  ImGui::SameLine();
  if (ImGui::RadioButton("Entro pelo IP", &role, 1)) ini_set_apply("online_host", host);
  if (role == 1 && ImGui::InputText("IP do host na rede virtual", host, sizeof host)) ini_set_apply("online_host", host);
  ImGui::SeparatorText("Apelido");
  if (ImGui::InputText("Nome no jogo", nick, sizeof nick)) ini_set_apply("nickname", *nick ? nick : "Player");
  ImGui::SeparatorText("Rede usada");
  static char labels[16][128], ips[16][20]; static int n = -1;
  if (n < 0 || ImGui::Button("Procurar adaptadores")) n = lan_menu_ifaces(labels, ips, 16);
  const char* cur = ini_value("lan_interface", "");
  const char* autolabel = "Automático (ZeroTier, Radmin, Hamachi, Tailscale; senão a rede com internet)";
  const char* shown = *cur ? cur : autolabel;
  for (int i = 0; i < n; i++) if (!strcmp(cur, ips[i])) shown = labels[i];
  if (ImGui::BeginCombo("Adaptador", shown)) {
    if (ImGui::Selectable(autolabel, !*cur)) ini_set_apply("lan_interface", "");
    for (int i = 0; i < n; i++) if (ImGui::Selectable(labels[i], !strcmp(cur, ips[i]))) ini_set_apply("lan_interface", ips[i]);
    ImGui::EndCombo();
  }
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("Escolha o adaptador da rede virtual (ZeroTier, Hamachi...) se o PC tiver mais de uma rede.");
  unsigned ip = lan_ip();
  ImGui::Text("Em uso: %s %s  %u.%u.%u.%u", lan_if_kind_name(), lan_if_name(), ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255);
  if (lan_off_host_net())
    colored_wrapped(ImVec4(1, 0.45f, 0.4f, 1), "Este PC não tem endereço na rede do host: o host não alcança você e a partida cai. Entre na mesma "
                    "rede (ZeroTier...). No Docker ou numa VM, use a rede do PC (docker run --network host).");
  static char peers[256]; static int peers_init;
  if (!peers_init) { snprintf(peers, sizeof peers, "%s", ini_value("lan_peers", "")); peers_init = 1; }
  if (ImGui::InputText("IPs dos amigos (opcional)", peers, sizeof peers)) ini_set_apply("lan_peers", peers);
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("Separados por vírgula. Só é preciso em redes sem broadcast (Tailscale, WireGuard); vale ao reabrir o jogo.");
  if (lan_if_nobc() && !*peers)
    ImGui::TextColored(ImVec4(1, 0.8f, 0.3f, 1), "Esta rede não leva broadcast: ponha o IP de um amigo acima (basta um dos dois lados).");
  ImGui::SeparatorText("Conferência");
  const ImVec4 ok(0.4f, 0.9f, 0.4f, 1), bad(1, 0.45f, 0.4f, 1);
  bool on = iv("online", 0) != 0;
  ImGui::TextColored(on ? ok : bad, on ? "Online ligado" : "Online desligado");
  if (role == 2 && lan_auto_hosting()) ImGui::TextColored(ok, "Automático: ninguém hospedava nesta rede, então este jogo hospeda");
  if (role == 0 || (role == 2 && lan_auto_hosting())) {
    ImGui::Text("Você hospeda. Seu IP na rede: %u.%u.%u.%u", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255);
#ifdef _WIN32
    int fw = lan_firewall_state();
    if (fw == -2) lan_firewall_check();
    if (fw == 1) ImGui::TextColored(ok, "Firewall do Windows: libera o jogo nas redes públicas (a ZeroTier é Pública)");
    else if (fw < -1) ImGui::TextDisabled("Firewall do Windows: verificando...");
    else {
      colored_wrapped(bad, "%s", fw == 0 ? "Firewall do Windows: bloqueia o jogo nas redes públicas, e a ZeroTier é Pública. Os amigos não conectam."
                                         : "Firewall do Windows: não consegui ler as regras.");
      if (ImGui::Button("Liberar o jogo no firewall")) lan_firewall_fix();
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("O Windows pede permissão de administrador e troca as regras deste jogo por uma que libera todos os tipos de rede.");
    }
#else
    ImGui::TextDisabled("Com firewall ligado (ufw, firewalld), libere o jogo ou as portas TCP 47443 e UDP 3478, 10025, 10125 e 47450.");
#endif
  } else {
    if (role == 2) ImGui::TextColored(ok, "Automático: você entra no jogo de quem hospeda nesta rede (ou hospeda, se ninguém hospedar)");
    else ImGui::TextColored(*host ? ok : bad, *host ? "Você entra no jogo de: %s" : "Escolha um host na lista ou digite o IP", host);
    char rip[20] = ""; unsigned short rp = 0; int rs = lan_reach_state(rip, &rp);
    if (rs == 1) ImGui::TextColored(ok, "O servidor do host responde (%s:%u)", rip, rp);
    else if (rs == 0 && strcmp(rip, "0.0.0.0")) colored_wrapped(bad, "O host (%s:%u) não responde: o jogo dele está aberto, com o online ligado e hospedando? O firewall dele libera redes públicas?", rip, rp);
    else if (rs == 0) colored_wrapped(bad, "Nenhum host apareceu na rede: o jogo de quem hospeda está aberto, com o online ligado?");
    else if (rs == -1) ImGui::TextDisabled("Testando a conexão com o host...");
    if (rs != -1 && on && ImGui::Button("Testar conexão com o host")) lan_reach_check();
  }
}

static void tab_body(void (*fn)(void), float footer) { ImGui::BeginChild("body", ImVec2(0, -footer)); fn(); ImGui::EndChild(); }

static void tab_about(void) {
  ImGui::TextWrapped("OpenJamboree: Super Mario Party Jamboree recompilado para PC a partir da sua própria cópia do jogo.");
  ImGui::Spacing();
  ImGui::TextWrapped("Feito com SwitchRecomp by MZ Labs (AGPL v3). Port original: drewkellar/OpenJamboree. Menu: Dear ImGui.");
  ImGui::TextWrapped("Nenhum arquivo do jogo, chave ou firmware vem junto: tudo sai do seu dump.");
}

/* SWR_MENU_TEST=<tab> (jogo, graficos, audio, controles, rede, sobre): tests open the menu on that tab and, 60 frames
   later, save what the window shows to captures/menu_<tab>.ppm (works with SWR_BACKGROUND=1, where nothing is on screen) */
static char g_test_tab[32]; static int g_test_frames = -1;
static int tab_flags(const char* name) { return g_test_frames >= 0 && g_test_frames < 3 && !strcmp(g_test_tab, name) ? ImGuiTabItemFlags_SetSelected : 0; }
static void test_shot(int w, int h) {
  if (g_test_frames < 0 || ++g_test_frames != 60) return;
  unsigned char* px = (unsigned char*)malloc((size_t)w * h * 3); if (!px) return;
  glPixelStorei(GL_PACK_ALIGNMENT, 1); glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px);
  char p[96]; plat_mkdir("captures"); snprintf(p, sizeof p, "captures/menu_%s.ppm", g_test_tab);
  FILE* f = fopen(p, "wb");
  if (f) { fprintf(f, "P6\n%d %d\n255\n", w, h); for (int y = h - 1; y >= 0; y--) fwrite(px + (size_t)y * w * 3, 1, (size_t)w * 3, f); fclose(f); }
  free(px);
}

extern "C" void menu_draw_gl(void) {
  if (g_test_frames < 0 && !g_test_tab[0]) { const char* e = getenv("SWR_MENU_TEST"); snprintf(g_test_tab, sizeof g_test_tab, "%s", e && *e ? e : "-");
    if (e && *e) { g_test_frames = 0; set_open(1); } }
  if (!g_open && !g_ready) return;
  int w, h; backend_window_size(&w, &h);
  if (!g_ready) setup(h);
  drain();
  if (!g_open) { g_capture = -1; return; }
  ImGuiIO& io = ImGui::GetIO();
  io.DisplaySize = ImVec2((float)w, (float)h);
  static std::chrono::steady_clock::time_point last; static bool have_last; auto now = std::chrono::steady_clock::now();
  io.DeltaTime = have_last ? std::chrono::duration<float>(now - last).count() : 1.0f / 60; if (io.DeltaTime <= 0) io.DeltaTime = 1.0f / 60;
  last = now; have_last = true;

  ImGui_ImplOpenGL3_NewFrame();
  ImGui::NewFrame();
  /* dim the game behind the menu */
  ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), io.DisplaySize, IM_COL32(0, 0, 0, 120));
  ImVec2 size(620 * g_scale, 480 * g_scale);
  ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(size, ImGuiCond_Always);
  ImGui::Begin("OpenJamboree", NULL, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings);
  /* the tab's content scrolls above the "Sair do jogo" row instead of running under it */
  float footer = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y * 2;
  bool controls_shown = false;
  if (ImGui::BeginTabBar("tabs")) {
    if (ImGui::BeginTabItem("Jogo", NULL, tab_flags("jogo"))) { tab_body(tab_game, footer); ImGui::EndTabItem(); }
    if (ImGui::BeginTabItem("Gráficos", NULL, tab_flags("graficos"))) { tab_body(tab_graphics, footer); ImGui::EndTabItem(); }
    if (ImGui::BeginTabItem("Áudio", NULL, tab_flags("audio"))) { tab_body(tab_audio, footer); ImGui::EndTabItem(); }
    if (ImGui::BeginTabItem("Controles", NULL, tab_flags("controles"))) { controls_shown = true; tab_body(tab_controls, footer); ImGui::EndTabItem(); }
    if (ImGui::BeginTabItem("Rede", NULL, tab_flags("rede"))) { tab_body(tab_network, footer); ImGui::EndTabItem(); }
    if (ImGui::BeginTabItem("Sobre", NULL, tab_flags("sobre"))) { tab_body(tab_about, footer); ImGui::EndTabItem(); }
    ImGui::EndTabBar();
  }
  if (!controls_shown) g_capture = -1;   /* typing in another tab must not rebind a key */
  ImGui::SetCursorPosY(ImGui::GetWindowHeight() - ImGui::GetFrameHeight() - ImGui::GetStyle().WindowPadding.y);
  if (ImGui::Button("Sair do jogo")) ImGui::OpenPopup("sair");
  ImGui::SameLine(); ImGui::TextDisabled("  Esc ou B fecha o menu");
  if (ImGui::BeginPopupModal("sair", NULL, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
    ImGui::Text("Sair do jogo? O que não foi salvo no jogo se perde.");
    if (ImGui::Button("Sair")) backend_request_quit();
    ImGui::SameLine(); if (ImGui::Button("Voltar")) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
  ImGui::End();
  ImGui::Render();

  /* draw on the window's own framebuffer, over the finished game frame */
  typedef void (APIENTRY *BindFB)(unsigned, unsigned);
  static BindFB bind = (BindFB)backend_gl_proc("glBindFramebuffer");
  if (bind) bind(0x8D40 /* GL_FRAMEBUFFER */, 0);
  glViewport(0, 0, w, h);
  ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
  test_shot(w, h);
}
