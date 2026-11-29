/* OpenJamboree LAN play: which virtual-LAN app an adapter belongs to, and the fixes its address needs.
   Pure functions (no sockets) so tools/ci/test_lan_kind.c can check them. Order = auto-pick preference. */
#pragma once
#include <string.h>

enum { IF_LAN, IF_ZEROTIER, IF_RADMIN, IF_HAMACHI, IF_TAILSCALE, IF_WIREGUARD, IF_KINDS };
static const char* const lan_kind_name[IF_KINDS]={"","ZeroTier","Radmin VPN","Hamachi","Tailscale","WireGuard"};

/* the auto pick prefers these without being told; layer-3 ones (Tailscale, WireGuard) only when they reach online_host
   or lan_peers, so a home-LAN player who also runs Tailscale keeps the home network */
static int lan_kind_auto(int kind){ return kind==IF_ZEROTIER || kind==IF_RADMIN || kind==IF_HAMACHI; }

/* name = adapter/interface name, desc = Windows adapter description (NULL elsewhere), ip in host order */
static int lan_if_kind(const char* name, const char* desc, unsigned ip){
#define LK_HAS(s) (strstr(name,s) || (desc && strstr(desc,s)))
  if(LK_HAS("ZeroTier") || !strncmp(name,"zt",2) || !strncmp(name,"feth",4)) return IF_ZEROTIER;   /* feth = ZeroTier on macOS */
  if(LK_HAS("Radmin") || (ip>>24)==26) return IF_RADMIN;
  if(LK_HAS("Hamachi") || !strncmp(name,"ham",3) || (ip>>24)==25) return IF_HAMACHI;
  /* 100.64/10 alone is not enough: phone hotspots and carrier NAT hand it out on real LANs */
  if(LK_HAS("Tailscale") || !strncmp(name,"tailscale",9) || (!strncmp(name,"utun",4) && (ip&0xFFC00000u)==0x64400000u)) return IF_TAILSCALE;
  if(LK_HAS("WireGuard") || !strncmp(name,"wg",2)) return IF_WIREGUARD;
#undef LK_HAS
  return IF_LAN; }

/* Tailscale and WireGuard are layer 3: no broadcast reaches the friends, only unicast */
static int lan_kind_nobc(int kind){ return kind==IF_TAILSCALE || kind==IF_WIREGUARD; }

/* a /32 (or missing) mask makes the "subnet broadcast" this PC's own address: give it a real subnet */
static unsigned lan_fix_mask(unsigned ip, unsigned mask){
  if(mask && mask!=0xFFFFFFFFu) return mask;
  return (ip&0xFFC00000u)==0x64400000u? 0xFFC00000u : 0xFFFFFF00u; }
