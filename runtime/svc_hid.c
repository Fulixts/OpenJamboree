/* SwitchRecomp - Copyright 2026 MZ Labs
   Licensed under the GNU Affero General Public License v3.0, see LICENSE.txt and NOTICE.txt.
   Forks and derived works have to keep the credit to SwitchRecomp by MZ Labs and the startup screen. */
/* hid. games read the shared memory directly, so we fill it in the real layout (17 entry LIFOs) */
#include "rt.h"
int g_pad_icons_xbox;   /* Windows uses the Xbox layout with pad_buttons=0 */
#include "hid_layout.h"
#include <math.h>

KShmem* kshmem_new(u64 size, const char* name);
u8* kshmem_ptr(KShmem* s);
static KShmem* g_hid_shm;
PadState g_pad;
PadState g_pad_player[WIN_PAD_PLAYERS];
u32 g_pad_players=1;
static u32 g_npad_on;   /* bit i: npad No(i+1), i = 1..7, is set up as a connected controller */
static u64 g_samp;
static u32 g_style_supported=0x7F;
static KEvent* g_style_ev[10];
static void no1_setup(void);
void hid_set_single(int on);
/* single Joy-Con mode: motion minigames (Super Mario Party Jamboree's Tilt-a-Golf, Hammer It Home...) ask for one
   Joy-Con through the controller applet and won't start on a Pro Controller. In that mode No1 is a right Joy-Con
   held on its own, and its motion sensor follows the right stick (IJKL keys, or the mouse in mouse mode): the stick
   tilts it up to about 60 degrees, the right stick button shakes it */
static u32 g_single;   /* bit i: npad No(i+1) asked to be one Joy-Con (local multiplayer: every player holds one) */
static u32 g_np_style[WIN_PAD_PLAYERS]={1}; static u64 g_hold_type=0;   /* style per npad; NpadJoyHoldType: 0 vertical, 1 horizontal */
static float g_mo_p[WIN_PAD_PLAYERS], g_mo_r[WIN_PAD_PLAYERS]; static u64 g_mo_t[WIN_PAD_PLAYERS];
#define SINGLE(st) ((st)&((1u<<3)|(1u<<4)))

static void lifo_push(u8* lifo, u32 esize, const void* state, u32 ssize, u64 samp){
  /* lifo header: unused, buffer_count, tail, count. entries: {u64 sampling_number; state}. the entry's sampling
     number is the state's one shifted left by one. SDK 20+ readers (nn::hid::GetNpadStates in tomodachi life:
     living the dream) retry until it matches, older SDKs only check that it doesn't change while they copy the
     state */
  u64 cnt=17, tail, count, tag=samp<<1; memcpy(&tail,lifo+0x10,8); memcpy(&count,lifo+0x18,8);
  tail=(tail+1)%cnt; u8* e=lifo+0x20+tail*esize;
  memcpy(e,&tag,8); memcpy(e+8,state,ssize);
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
  memcpy(lifo+8,&cnt,8); memcpy(lifo+0x10,&tail,8); if(count<16) count++; memcpy(lifo+0x18,&count,8);
}

/* npad index: 0..7 = No1..No8, 8 = Handheld (0x20), 9 = Other (0x10) */
static void npad_setup(u8* base, int idx, u32 style, u32 devtype){
  u8* e=base+HO_HidSharedMemory_npad+idx*HS_HidNpadSharedMemoryEntry;
  memcpy(e+HO_HidNpadInternalState_style_set,&style,4);
  u32 jam=0; memcpy(e+HO_HidNpadInternalState_joy_assignment_mode,&jam,4);
  u32 col[3]={1,0xFF323232u,0xFF0A0A0A}; memcpy(e+HO_HidNpadInternalState_full_key_color,col,12);
  u32 jc[5]={1,0xFF3C3C3Cu,0xFF0A0A0A,0xFF3C3C3Cu,0xFF0A0A0A}; memcpy(e+HO_HidNpadInternalState_joy_color,jc,20);
  memcpy(e+HO_HidNpadInternalState_device_type,&devtype,4);
  u64 props=(1ull<<0)|(1ull<<1)|(1ull<<2)|(1ull<<3)|(1ull<<11)|(1ull<<12); /* charging, powered, dual joy... + abxy + plus/minus */
  memcpy(e+HO_HidNpadInternalState_system_properties,&props,8);
  u32 bat[3]={4,4,4}; memcpy(e+HO_HidNpadInternalState_battery_level,bat,12);
  u32 fattr=0; memcpy(e+HO_HidNpadInternalState_applet_footer_ui_attribute,&fattr,4);
  u8 ftype= idx==8? 4 : 3; e[HO_HidNpadInternalState_applet_footer_ui_type]=ftype;   /* handheld / pro controller */
}

/* a connected controller's NpadCommonState; returns its buttons with the stick directions */
static u64 pad_common_state(const PadState* p, u8 st[0x28]){
  memset(st,0,0x28);
  u64 btn=p->buttons;
  /* sticks also set the stick-direction button bits, like hw */
  if(p->lx<-16000) btn|=1ull<<16; if(p->ly>16000) btn|=1ull<<17; if(p->lx>16000) btn|=1ull<<18; if(p->ly<-16000) btn|=1ull<<19;
  if(p->rx<-16000) btn|=1ull<<20; if(p->ry>16000) btn|=1ull<<21; if(p->rx>16000) btn|=1ull<<22; if(p->ry<-16000) btn|=1ull<<23;
  memcpy(st+HO_HidNpadCommonState_sampling_number,&g_samp,8);
  memcpy(st+HO_HidNpadCommonState_buttons,&btn,8);
  i32 s4[4]={p->lx,p->ly,p->rx,p->ry}; memcpy(st+HO_HidNpadCommonState_analog_stick_l,s4,16);
  u32 attr=1; memcpy(st+HO_HidNpadCommonState_attributes,&attr,4);   /* IsConnected */
  return btn;
}

/* players 2-8 (local multiplayer): npad No(i+1) is a Pro Controller when the game takes one, else a Joy-Con pair,
   like No1; on=0 disconnects it (no style, no device) */
/* a single Joy-Con's own button LIFO in npad entry e, from that player's pad (btn: its buttons with the stick bits) */
static void single_push(u8* e, const PadState* p, u64 btn, const u8* st, u32 style){
  if(!SINGLE(style)) return;
    int right=(style>>4)&1; u8 sj[0x28]; memcpy(sj,st,sizeof sj); i32 z4[4]={0,0,0,0};
    i32 x=p->lx, y=p->ly; u64 jb=btn&~(0xFull|(0xFull<<12)|(0xFFull<<16));
    /* one Joy-Con has a single stick and a right one no d-pad: the pad's d-pad (arrow keys) moves the stick */
    if(!x && !y){ if(btn&(1ull<<12)) x=-32767; if(btn&(1ull<<14)) x=32767; if(btn&(1ull<<13)) y=32767; if(btn&(1ull<<15)) y=-32767; }
    /* the game reads the Joy-Con's own buttons. Held sideways (horizontal hold, the menus), a right Joy-Con's
       X is on the right: the pad's A presses X, B presses A, Y presses B, X presses Y, and the stick turns with it.
       Held upright (vertical hold) the buttons are where they are */
    if(g_hold_type==1 && right){ if(btn&1) jb|=1ull<<2; if(btn&2) jb|=1ull<<0; if(btn&8) jb|=1ull<<1; if(btn&4) jb|=1ull<<3; i32 t=x; x=-y; y=t; }
    else if(g_hold_type==1){ /* left Joy-Con sideways: its d-pad buttons are the face buttons */
      if(btn&1) jb|=1ull<<15; if(btn&2) jb|=1ull<<12; if(btn&8) jb|=1ull<<13; if(btn&4) jb|=1ull<<14; i32 t=x; x=y; y=-t; }
    else jb|=btn&0xF;
    int sb0= right? 20 : 16; if(x<-16000) jb|=1ull<<sb0; if(y>16000) jb|=1ull<<(sb0+1); if(x>16000) jb|=1ull<<(sb0+2); if(y<-16000) jb|=1ull<<(sb0+3);
    /* held on its own, the Joy-Con's side buttons SL/SR are its L/R: the pad's L/R press them */
    int sb= right? 26 : 24; if(btn&(1ull<<6)) jb|=1ull<<sb; if(btn&(1ull<<7)) jb|=1ull<<(sb+1);
    memcpy(sj+HO_HidNpadCommonState_buttons,&jb,8);
    if(right){ z4[2]=x; z4[3]=y; } else { z4[0]=x; z4[1]=y; }
    memcpy(sj+HO_HidNpadCommonState_analog_stick_l,z4,16);
    { u32 at= right? 1u|(1u<<4) : 1u|(1u<<2); memcpy(sj+HO_HidNpadCommonState_attributes,&at,4); }   /* IsConnected + IsRightConnected / IsLeftConnected */
    lifo_push(e+(right? HO_HidNpadInternalState_joy_right_lifo : HO_HidNpadInternalState_joy_left_lifo),HS_HidNpadCommonStateAtomicStorage,sj,0x28,g_samp); }

/* a single Joy-Con's motion for player i (npad entry e): it follows that player's right stick, the right stick
   button shakes it. six: the at-rest sample, copied. eh: the handheld entry (No1 only) */
static void motion_push(u8* e, int i, const PadState* p, const u8* six0, u8* eh){
  if(!SINGLE(g_np_style[i])) return;
  u8 six[HS_HidSixAxisSensorState]; memcpy(six,six0,sizeof six);
    u64 now=plat_ns(); float dt= g_mo_t[i]? (float)((double)(now-g_mo_t[i])/1e9) : 1.f/60.f; g_mo_t[i]=now; if(dt<1e-4f) dt=1e-4f; if(dt>.1f) dt=.1f;
    float tp=-(float)p->ry/32767.f*1.05f, tr=(float)p->rx/32767.f*1.05f, k=1.f-expf(-dt*14.f);
    float np=g_mo_p[i]+(tp-g_mo_p[i])*k, nr=g_mo_r[i]+(tr-g_mo_r[i])*k, wp=(np-g_mo_p[i])/dt, wr=(nr-g_mo_r[i])/dt; g_mo_p[i]=np; g_mo_r[i]=nr;
    float cp=cosf(np), sp=sinf(np), cr=cosf(nr), sr=sinf(nr);
    float R[9]={cr,0,sr, sp*sr,cp,-sp*cr, -cp*sr,sp,cp*cr};   /* Rx(pitch) * Ry(roll), rows */
    float acc2[3]={-R[6],-R[7],-R[8]};   /* gravity (0,0,-1) in the sensor's frame: R^T * g */
    if(p->buttons&(1ull<<5)){ float ph=(float)((double)now/1e9*2*3.14159265*9.0); acc2[2]+=2.5f*sinf(ph); acc2[0]+=1.2f*cosf(ph); wp+=9.f*cosf(ph); }
    float w[3]={wp/6.2831853f,wr/6.2831853f,0}, ang[3]={np/6.2831853f,nr/6.2831853f,0};
    memcpy(six+HO_HidSixAxisSensorState_acceleration,acc2,12); memcpy(six+HO_HidSixAxisSensorState_acceleration+12,w,12);
    memcpy(six+HO_HidSixAxisSensorState_acceleration+24,ang,12); memcpy(six+HO_HidSixAxisSensorState_direction,R,36);
    int right=(g_np_style[i]>>4)&1;
    lifo_push(e+(right? HO_HidNpadInternalState_joy_right_six_axis_sensor_lifo : HO_HidNpadInternalState_joy_left_six_axis_sensor_lifo),HS_HidSixAxisSensorStateAtomicStorage,six,sizeof six,g_samp);
    if(eh) lifo_push(eh+HO_HidNpadInternalState_handheld_six_axis_sensor_lifo,HS_HidSixAxisSensorStateAtomicStorage,six,sizeof six,g_samp); }

/* npad i's one style: one Joy-Con when asked or when it is all the game takes (JoyRight if allowed), else a Pro
   Controller if the game takes it, else dual Joy-Cons. Two style bits at once never happen on hw and
   nn::hid::GetVibrationDeviceHandles aborts on it (kirby and the forgotten land at boot) */
static void np_apply(u8* b, int i){
  static int off=-1; if(off<0) off=getenv("SWR_NO_SINGLE_JOYCON")!=NULL;
  u32 sj=g_style_supported&((1u<<3)|(1u<<4)), only=sj && !(g_style_supported&7u), st;
  if(!off && sj && ((g_single>>i&1) || only)) st= (sj>>4)&1? 1u<<4 : 1u<<3;
  else if((g_style_supported&1) || !(g_style_supported&(1u<<2))) st=1u<<0;   /* FullKey, device: Pro Controller */
  else st=1u<<2;                                                               /* JoyDual, devices: left + right Joy-Con */
  npad_setup(b,i,st, st==1u? 1u<<0 : st==(1u<<2)? (1u<<4)|(1u<<5) : st==(1u<<4)? 1u<<5 : 1u<<4); g_np_style[i]=st;
  if(SINGLE(st)){ u32 single=1; memcpy(b+HO_HidSharedMemory_npad+i*HS_HidNpadSharedMemoryEntry+HO_HidNpadInternalState_joy_assignment_mode,&single,4); } }

/* players 2-8 (local multiplayer) follow the same styles as No1; on=0 disconnects (no style, no device) */
static void extra_setup(u8* b, int i, int on){
  if(on) np_apply(b,i);
  else { g_np_style[i]=0;
    u8* e=b+HO_HidSharedMemory_npad+i*HS_HidNpadSharedMemoryEntry; u32 z=0;
    memcpy(e+HO_HidNpadInternalState_style_set,&z,4); memcpy(e+HO_HidNpadInternalState_device_type,&z,4);
  }
  if(g_style_ev[i]) kevent_signal(g_style_ev[i]);
}

void hid_update(void){
  if(!g_hid_shm) return;
  u8* b=kshmem_ptr(g_hid_shm);
  g_samp++;
  u8 st[0x28];
  u64 btn=pad_common_state(&g_pad,st);
  /* No1 = pro / dual joycon, Handheld = attached */
  u8* e0=b+HO_HidSharedMemory_npad;
  lifo_push(e0+HO_HidNpadInternalState_full_key_lifo,HS_HidNpadCommonStateAtomicStorage,st,0x28,g_samp);
  lifo_push(e0+HO_HidNpadInternalState_joy_dual_lifo,HS_HidNpadCommonStateAtomicStorage,st,0x28,g_samp);
  lifo_push(e0+HO_HidNpadInternalState_handheld_lifo,HS_HidNpadCommonStateAtomicStorage,st,0x28,g_samp);
  u8* eh=b+HO_HidSharedMemory_npad+8*HS_HidNpadSharedMemoryEntry;
  lifo_push(eh+HO_HidNpadInternalState_handheld_lifo,HS_HidNpadCommonStateAtomicStorage,st,0x28,g_samp);
  lifo_push(eh+HO_HidNpadInternalState_full_key_lifo,HS_HidNpadCommonStateAtomicStorage,st,0x28,g_samp);
  /* unused npads still need a sampling number, the SDK looks at it. No2..No8 are players 2-8 when they have a
     controller (g_pad_players, filled by the Windows backend) */
  u8 z[0x28]; memset(z,0,sizeof z); memcpy(z,&g_samp,8);
  u32 players=__atomic_load_n(&g_pad_players,__ATOMIC_RELAXED);
  for(int i=1;i<10;i++){ if(i==8) continue; u8* e=b+HO_HidSharedMemory_npad+i*HS_HidNpadSharedMemoryEntry;
    int on= i<WIN_PAD_PLAYERS && (players>>i&1);
    if(i<WIN_PAD_PLAYERS && on!=(int)(g_npad_on>>i&1)){
      g_npad_on^=1u<<i; extra_setup(b,i,on);
      LOG("hid: controller %d %s\n",i+1,on? "connected (player's own controller)" : "disconnected"); }
    if(on){ u8 sp[0x28]; u64 pb=pad_common_state(&g_pad_player[i],sp); single_push(e,&g_pad_player[i],pb,sp,g_np_style[i]);
      lifo_push(e+HO_HidNpadInternalState_full_key_lifo,HS_HidNpadCommonStateAtomicStorage,sp,0x28,g_samp);
      lifo_push(e+HO_HidNpadInternalState_joy_dual_lifo,HS_HidNpadCommonStateAtomicStorage,sp,0x28,g_samp); }
    else { lifo_push(e+HO_HidNpadInternalState_full_key_lifo,HS_HidNpadCommonStateAtomicStorage,z,0x28,g_samp);
      if(i<WIN_PAD_PLAYERS) lifo_push(e+HO_HidNpadInternalState_joy_dual_lifo,HS_HidNpadCommonStateAtomicStorage,z,0x28,g_samp); } }
  single_push(e0,&g_pad,btn,st,g_np_style[0]);
  /* six-axis: at rest, gravity down */
  u8 six[HS_HidSixAxisSensorState]; memset(six,0,sizeof six);
  { u64 dtn=16666667ull; memcpy(six,&dtn,8); } memcpy(six+8,&g_samp,8);   /* delta time (ns), sampling number */
  float acc[3]={0,0,-1}; memcpy(six+HO_HidSixAxisSensorState_acceleration,acc,12);
  float dir[9]={1,0,0, 0,1,0, 0,0,1}; memcpy(six+HO_HidSixAxisSensorState_direction,dir,36);
  u32 sattr=1; memcpy(six+HO_HidSixAxisSensorState_attributes,&sattr,4);
  lifo_push(e0+HO_HidNpadInternalState_full_key_six_axis_sensor_lifo,HS_HidSixAxisSensorStateAtomicStorage,six,sizeof six,g_samp);
  lifo_push(e0+HO_HidNpadInternalState_joy_dual_left_six_axis_sensor_lifo,HS_HidSixAxisSensorStateAtomicStorage,six,sizeof six,g_samp);
  lifo_push(e0+HO_HidNpadInternalState_joy_dual_right_six_axis_sensor_lifo,HS_HidSixAxisSensorStateAtomicStorage,six,sizeof six,g_samp);
  for(int i=1;i<WIN_PAD_PLAYERS;i++) if(g_npad_on>>i&1){ u8* e=b+HO_HidSharedMemory_npad+i*HS_HidNpadSharedMemoryEntry;   /* players 2-8: at rest */
    lifo_push(e+HO_HidNpadInternalState_full_key_six_axis_sensor_lifo,HS_HidSixAxisSensorStateAtomicStorage,six,sizeof six,g_samp);
    lifo_push(e+HO_HidNpadInternalState_joy_dual_left_six_axis_sensor_lifo,HS_HidSixAxisSensorStateAtomicStorage,six,sizeof six,g_samp);
    lifo_push(e+HO_HidNpadInternalState_joy_dual_right_six_axis_sensor_lifo,HS_HidSixAxisSensorStateAtomicStorage,six,sizeof six,g_samp); }
  if(!SINGLE(g_np_style[0])) lifo_push(eh+HO_HidNpadInternalState_handheld_six_axis_sensor_lifo,HS_HidSixAxisSensorStateAtomicStorage,six,sizeof six,g_samp);   /* one entry per sample: single mode pushes the moving one below */
  motion_push(e0,0,&g_pad,six,eh);
  for(int i=1;i<WIN_PAD_PLAYERS;i++) if(g_npad_on>>i&1) motion_push(b+HO_HidSharedMemory_npad+i*HS_HidNpadSharedMemoryEntry,i,&g_pad_player[i],six,NULL);
  /* touch */
  u8 ts[HS_HidTouchScreenState]; memset(ts,0,sizeof ts); memcpy(ts,&g_samp,8);
  if(g_pad.touch){ u32 cnt=1; memcpy(ts+HO_HidTouchScreenState_count,&cnt,4);
    u8* t=ts+HO_HidTouchScreenState_touches; u64 dt=0; memcpy(t,&dt,8); u32 attr2=0, fid=0; memcpy(t+8,&attr2,4); memcpy(t+12,&fid,4);
    u32 xy[4]={(u32)g_pad.tx,(u32)g_pad.ty,20,20}; memcpy(t+16,xy,16); }
  lifo_push(b+HO_HidSharedMemory_touchscreen+HO_HidTouchScreenSharedMemoryFormat_lifo,HS_HidTouchScreenStateAtomicStorage,ts,sizeof ts,g_samp);
  /* keyboard/mouse/debug pad: only bump the counters */
  u8 kb[HS_HidKeyboardState]; memset(kb,0,sizeof kb); memcpy(kb,&g_samp,8);
  lifo_push(b+HO_HidSharedMemory_keyboard,8+HS_HidKeyboardState,kb,sizeof kb,g_samp);
  u8 ms[HS_HidMouseState]; memset(ms,0,sizeof ms); memcpy(ms,&g_samp,8);
  lifo_push(b+HO_HidSharedMemory_mouse,8+HS_HidMouseState,ms,sizeof ms,g_samp);
  u8 dp[HS_HidDebugPadState]; memset(dp,0,sizeof dp); memcpy(dp,&g_samp,8);
  lifo_push(b+HO_HidSharedMemory_debug_pad,8+HS_HidDebugPadState,dp,sizeof dp,g_samp);
}

static int hid_applet_res(SvcObj* o, IpcCtx* c){
  if(c->cmd==0){ out_copy_h(c,h_new(&g_hid_shm->o)); return 0; }
  return stub_ok(o,c); }

static int hid_vibration_list(SvcObj* o, IpcCtx* c){ (void)o; (void)c; return 0; }   /* IActiveVibrationDeviceList: 0 ActivateVibrationDevice */

static u64 g_comm_mode=0, g_handheld_mode=0;

static int hid_disp(SvcObj* o, IpcCtx* c){
  switch(c->cmd){
    case 0: out_obj(c,svcobj_new("IAppletResource",hid_applet_res,0)); return 0;
    case 40: out_copy_h(c,h_new(&kevent_new("xpad id",0)->o)); return 0;         /* AcquireXpadIdEventHandle */
    case 55: case 59: out64(c,0); return 0;                                        /* GetXpadIds: none */
    case 58: case 62: out_copy_h(c,h_new(&kshmem_new(0x1000,"hid lifo")->o)); return 0;
    case 68: out8(c,1); return 0;                                                  /* IsSixAxisSensorFusionEnabled */
    case 82: { u32 id=(in32(c,0)>>8)&0xFF; int i= id<WIN_PAD_PLAYERS? (int)id : 0;   /* IsSixAxisSensorAtRest: a single Joy-Con is in the player's hand. */
      out8(c,SINGLE(g_np_style[i])? 0 : 1); return 0; }                         /* handle byte 1 = npad id; handheld (0x20) moves with No1 */
    case 69: case 70: case 71: case 72: case 73: case 74: case 75: case 76: case 77: case 78: case 79: case 80: case 81: case 83: case 84: case 85: case 86: case 87: case 88: case 89:
      if(c->cmd==71||c->cmd==73||c->cmd==79||c->cmd==84||c->cmd==86||c->cmd==88){ out32(c,0); out32(c,0); } return 0;
    case 100: g_style_supported=in32(c,0); no1_setup(); return 0;                  /* SetSupportedNpadStyleSet */
    case 101: out32(c,g_style_supported); return 0;
    case 106: { u32 id=in32(c,0); int i= id==0x20? 8 : id==0x10? 9 : (int)(id&7);
      if(!g_style_ev[i]){ g_style_ev[i]=kevent_new("npad style",0); kobj_ref(&g_style_ev[i]->o); kevent_signal(g_style_ev[i]); }
      out_copy_h(c,h_new(&g_style_ev[i]->o)); return 0; }
    case 108: { u32 id=in32(c,0); u64 led= id<8? (1ull<<id) : 0; out64(c,led); return 0; }   /* GetPlayerLedPattern */
    case 120: g_hold_type=in64(c,8); { static int said; if(said<8){ said++; LOG("hid: Joy-Con hold type %s\n",g_hold_type? "horizontal" : "vertical"); } } return 0;
    case 121: out64(c,g_hold_type); return 0;                                      /* GetNpadJoyHoldType */
    case 127: g_handheld_mode=in64(c,8); return 0;
    case 128: out64(c,g_handheld_mode); return 0;                                  /* GetNpadHandheldActivationMode */
    case 129: out32(c,0); return 0;                                                /* GetNpadFullKeyGripColor... */
    case 133: case 134: case 135: case 136: case 137: case 138: out8(c,0); return 0;
    case 200: { u32 h=in32(c,0); u32 dev=(h>>16)&0xFF; out32(c,1); out32(c,dev==0? 1 : 2); return 0; }  /* GetVibrationDeviceInfo: LRA, left/right */
    case 202: { float v[4]={0.f,160.f,0.f,320.f}; outbytes(c,v,16); return 0; }  /* GetActualVibrationValue */
    case 203: out_obj(c,svcobj_new("IActiveVibrationDeviceList",hid_vibration_list,0)); return 0;
    case 205: case 211: out8(c,1); return 0;                                       /* IsVibrationPermitted / Mounted */
    case 208: out32(c,0); return 0;
    case 400: out8(c,0); return 0;                                                 /* IsUsbFullKeyControllerEnabled */
    case 1000: g_comm_mode=in64(c,8); return 0;
    case 1001: out64(c,g_comm_mode); return 0;
    case 1003: out8(c,0); return 0;
    case 122: case 123: case 124: { u32 id=in32(c,0); if(id<WIN_PAD_PLAYERS){   /* SetNpadJoyAssignmentModeSingle(ByDefault) / Dual, per npad */
      u32 m= c->cmd==124? g_single&~(1u<<id) : g_single|(1u<<id); if(m!=g_single){ g_single=m; no1_setup(); } } return 0; }
    case 102: case 103: case 104: case 107: case 109: case 125: case 126: case 130: case 131: case 132:
    case 201: case 204: case 206: case 207: case 209: case 210: case 212:
    case 1002: case 1004:
    case 300: case 301: case 302: case 303: case 304: case 305: case 306: case 307: case 308: case 309: case 310: case 311: case 312: case 313: case 314: case 315: case 316: case 317:
    case 60: case 61: case 63: case 64: case 65: case 66: case 67: case 91:
    case 1: case 11: case 21: case 31: case 32: case 51: case 56: return 0;
  }
  return stub_ok(o,c); }

static SvcObj* new_hid(void){ return svcobj_new("hid",hid_disp,0); }

static int hidsys_disp(SvcObj* o, IpcCtx* c){ (void)o; (void)c; return 0; }

static SvcObj* new_hidsys(void){ return svcobj_new("hid:sys",hidsys_disp,0); }

static void no1_setup(void){ if(!g_hid_shm) return; u8* b=kshmem_ptr(g_hid_shm);
  np_apply(b,0);
  if(g_style_ev[0]) kevent_signal(g_style_ev[0]);
  for(int i=1;i<WIN_PAD_PLAYERS;i++) if(g_npad_on>>i&1) extra_setup(b,i,1); }   /* players 2-8 follow the supported styles */

int hid_get_single(void){ return g_single&1; }
/* F9, single_joycon= and the controller applet: every player holds one Joy-Con (or none does) */
void hid_set_single(int on){
  u32 m= on? (1u<<WIN_PAD_PLAYERS)-1 : 0; if(g_single==m) return; g_single=m;
  LOG("hid: controller 1 %s (supported styles %x)\n",on? "set to one Joy-Con: motion follows the right stick, right stick button shakes" : "back to a full controller",g_style_supported);
  no1_setup(); }

void svc_hid_init(void){
  g_hid_shm=kshmem_new(0x40000,"hid"); kobj_ref(&g_hid_shm->o);
  { const char* e=getenv("SWR_SINGLE_JOYCON"); if(e && *e=='1') g_single=(1u<<WIN_PAD_PLAYERS)-1; }   /* start as one Joy-Con (motion) */
  u8* b=kshmem_ptr(g_hid_shm);
  no1_setup();
  npad_setup(b,8,1u<<1,(1u<<2)|(1u<<3));              /* Handheld */
  hid_update(); hid_update();
  svc_register("hid",new_hid); svc_register("hid:sys",new_hidsys);
}
