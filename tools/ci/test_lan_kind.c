/* checks runtime/lan_kind.h: cc -Iruntime tools/ci/test_lan_kind.c -o t && ./t */
#include <assert.h>
#include <stdio.h>
#include "lan_kind.h"
#define IP(a,b,c,d) (((unsigned)(a)<<24)|((b)<<16)|((c)<<8)|(d))
int main(void){
  assert(lan_if_kind("ZeroTier One [8056c2e21c]", "ZeroTier Virtual Port", IP(10,147,17,5))==IF_ZEROTIER);
  assert(lan_if_kind("ztabcdef12", NULL, IP(10,147,17,5))==IF_ZEROTIER);
  assert(lan_if_kind("feth2731", NULL, IP(172,22,1,9))==IF_ZEROTIER);
  assert(lan_if_kind("Radmin VPN", "Famatech Radmin VPN Ethernet Adapter", IP(26,10,0,2))==IF_RADMIN);
  assert(lan_if_kind("Ethernet 3", "LogMeIn Hamachi Virtual Ethernet Adapter", IP(25,1,2,3))==IF_HAMACHI);
  assert(lan_if_kind("ham0", NULL, IP(25,1,2,3))==IF_HAMACHI);
  assert(lan_if_kind("utun4", NULL, IP(100,101,5,6))==IF_TAILSCALE);
  assert(lan_if_kind("Tailscale", "Tailscale Tunnel", IP(100,64,0,1))==IF_TAILSCALE);
  assert(lan_if_kind("wg0", NULL, IP(10,8,0,2))==IF_WIREGUARD);
  assert(lan_if_kind("en0", NULL, IP(192,168,0,10))==IF_LAN);
  assert(lan_if_kind("Wi-Fi", "Intel(R) Wi-Fi 6", IP(100,128,0,1))==IF_LAN);   /* just outside 100.64/10 */
  assert(lan_if_kind("Wi-Fi", "Intel(R) Wi-Fi 6", IP(100,72,3,4))==IF_LAN);     /* carrier NAT / hotspot on a real LAN */
  assert(lan_if_kind("en0", NULL, IP(100,72,3,4))==IF_LAN);
  assert(lan_kind_auto(IF_ZEROTIER) && lan_kind_auto(IF_RADMIN) && lan_kind_auto(IF_HAMACHI) && !lan_kind_auto(IF_TAILSCALE) && !lan_kind_auto(IF_WIREGUARD) && !lan_kind_auto(IF_LAN));
  (void)lan_kind_name;
  assert(lan_kind_nobc(IF_TAILSCALE) && lan_kind_nobc(IF_WIREGUARD) && !lan_kind_nobc(IF_ZEROTIER) && !lan_kind_nobc(IF_HAMACHI));
  assert(lan_fix_mask(IP(100,70,1,2),0xFFFFFFFFu)==0xFFC00000u);
  assert(lan_fix_mask(IP(10,8,0,2),0xFFFFFFFFu)==0xFFFFFF00u);
  assert(lan_fix_mask(IP(10,8,0,2),0)==0xFFFFFF00u);
  assert(lan_fix_mask(IP(25,1,2,3),0xFF000000u)==0xFF000000u);
  puts("lan_kind: ok"); return 0; }
