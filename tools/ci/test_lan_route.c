/* SwitchRecomp - Copyright 2026 MZ Labs. AGPL v3; see LICENSE.txt and NOTICE.txt.
   Linux fixture: call the real lan_pick with a controlled interface list and route answers.
   No actual packets, VPN daemon, driver, routes, or elevated test privileges. */
#include <assert.h>
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <errno.h>
#include "rt.h"

void lan_pick(void); u32 lan_ip(void); int lan_if_nobc(void);int lan_off_host_net(void);
#define IP(a,b,c,d) (((u32)(a)<<24)|((u32)(b)<<16)|((u32)(c)<<8)|(d))
#define HOME IP(192,168,8,10)
#define WG IP(10,20,1,4)
#define WPEER IP(10,90,4,8)
#define ZT IP(10,20,5,6)
#define ZPEER IP(10,20,5,10)
static struct ifaddrs ifs[4]; static struct sockaddr_in addrs[4], masks[4]; static int nif, failed;
static u32 dst, source, selected; static const char *host="",*peers="",*manual="";
static void iface(const char* name,u32 ip,u32 mask,unsigned flags){
  int i=nif++; assert(i<4); if(i) ifs[i-1].ifa_next=&ifs[i]; memset(&ifs[i],0,sizeof ifs[i]);
  addrs[i].sin_family=AF_INET; addrs[i].sin_addr.s_addr=htonl(ip); masks[i].sin_family=AF_INET; masks[i].sin_addr.s_addr=htonl(mask);
  ifs[i].ifa_name=(char*)name; ifs[i].ifa_flags=IFF_UP|IFF_RUNNING|flags;
  ifs[i].ifa_addr=(struct sockaddr*)&addrs[i]; ifs[i].ifa_netmask=(struct sockaddr*)&masks[i];
}
int __wrap_getifaddrs(struct ifaddrs** p){*p=nif?ifs:NULL;return 0;}
void __wrap_freeifaddrs(struct ifaddrs* p){(void)p;}
int __wrap_socket(int domain,int type,int protocol){assert(domain==AF_INET && type==SOCK_DGRAM);(void)protocol;return 812;}
int __wrap_connect(int fd,const struct sockaddr* a,socklen_t n){
  assert(fd==812 && n==sizeof(struct sockaddr_in) && a->sa_family==AF_INET);
  u32 ip=ntohl(((const struct sockaddr_in*)a)->sin_addr.s_addr);
  if(ip==dst && source){assert(ntohs(((const struct sockaddr_in*)a)->sin_port)==47450);selected=source;return 0;}
  if(ip==IP(8,8,8,8)){selected=HOME;return 0;} /* existing default-route query */
  errno=ENETUNREACH;return -1;
}
int __wrap_getsockname(int fd,struct sockaddr* a,socklen_t* n){
  assert(fd==812 && *n>=sizeof(struct sockaddr_in));struct sockaddr_in* v=(struct sockaddr_in*)a;
  v->sin_family=AF_INET;v->sin_addr.s_addr=htonl(selected);return 0;
}
int __wrap_close(int fd){assert(fd==812);return 0;}
const char* ini_value(const char* k,const char* def){
 if(!strcmp(k,"online_host"))return host;if(!strcmp(k,"lan_peers"))return peers;if(!strcmp(k,"lan_interface"))return manual;return def;
}
void logf_(int lvl,const char* fmt,...){(void)lvl;(void)fmt;}
void pm_init(PMutex* m){(void)m;}void pm_lock(PMutex* m){(void)m;}void pm_unlock(PMutex* m){(void)m;}
static void check(const char* label,u32 expect){
 lan_pick();if(lan_ip()!=expect){fprintf(stderr,"%s: wrong adapter\n",label);failed++;}
}
int main(void){
  /* The host is reached through a routed /32, not the made-up /24 used for guest broadcasts. */
  iface("eth0",HOME,0xffffff00,IFF_BROADCAST);iface("wg0",WG,0xffffffff,IFF_POINTOPOINT);
  iface("ztprivate",ZT,0xffff0000,IFF_BROADCAST);
  host="10.90.4.8";dst=WPEER;source=WG;check("explicit host on routed VPN",WG);assert(lan_if_nobc() && !lan_off_host_net());
  host="auto";peers="10.90.4.8";check("configured peer on routed VPN",WG);
  manual="192.168.8.10";check("explicit adapter wins over route",HOME);manual="";
  host="auto";peers="";check("no configured peers keeps prior auto policy",ZT);

  /* Both physical and virtual adapters claim the prefix; the actual route uses the second. */
  nif=0;iface("eth0",IP(10,20,5,3),0xffffff00,IFF_BROADCAST);iface("ztprivate",ZT,0xffffff00,IFF_BROADCAST);
  host="10.20.5.10";dst=ZPEER;source=ZT;check("overlapping prefixes",ZT);
  source=0;check("no route retains subnet fallback",IP(10,20,5,3));
  if(failed)return 1;puts("LAN target route, explicit adapter and fallbacks: OK");return 0;
}
