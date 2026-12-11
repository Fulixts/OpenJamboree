/* SwitchRecomp - Copyright 2026 MZ Labs. AGPL v3; see LICENSE.txt and NOTICE.txt.
   Synthetic players, the production room RPCs, no sockets, secrets or game files. */
#include <assert.h>
#include "../../runtime/npln.c"

#define SVC "/nn.npln.matchmaking.v1.GameSessionService/"
#define AUTH "/nn.npln.auth.v1.Auth/"
#define CURRENT "tenants/current/users/current"

const char* ini_value(const char* k,const char* fallback){ return strcmp(k,"online_match_size")?fallback:"2"; }
u32 online_host_ip(void){ return 0x7f000001; }
u64 plat_ns(void){ static u64 ns; return ++ns; }
void pm_init(PMutex* m){ (void)m; }  /* This harness serializes whole RPCs. */
void pm_lock(PMutex* m){ (void)m; }
void pm_unlock(PMutex* m){ (void)m; }
void logf_(int lvl,const char* fmt,...){ (void)lvl; (void)fmt; }

static PB call(const char* path,PB req,int expected){
  PB out={0}; int status=-1;
  assert(npln_call(path,req.p,req.n,&status,&out.p,&out.n)==0);
  free(req.p); if(status!=expected) fprintf(stderr,"%s: status %d, expected %d\n",path,status,expected);
  assert(status==expected); return out;
}
static PB sub(PB* b,unsigned field){
  const u8* p; size_t n; assert(pb_get(b->p,b->n,field,&p,&n,NULL));
  return (PB){(u8*)p,n,0}; /* borrowed; don't free */
}
static void login(const char* label,char* token,size_t cap){
  PB ext={0},q={0}; pb_str(&ext,1,label); pb_str(&q,1,"tenants/t-adf89f68-lp1"); pb_msg(&q,3,&ext);
  npln_set_caller(NULL); PB u=call(AUTH "CreateUser",q,0); char user[96]; pb_getstr(u.p,u.n,1,user,sizeof user); free(u.p);
  q=(PB){0}; pb_str(&q,1,user); pb_str(&ext,1,label); pb_msg(&q,2,&ext);
  PB r=call(AUTH "IssueToken",q,0), t=sub(&r,1); pb_getstr(t.p,t.n,2,token,cap); assert(*token); free(r.p);
}
static void make_room(const char* token,char* room,size_t cap){
  npln_set_caller(token); PB req={0},ticket={0},user={0},opts={0};
  pb_str(&req,1,"tenants/current"); pb_str(&ticket,2,"BqP4");
  pb_str(&user,1,CURRENT); pb_msg(&ticket,3,&user); pb_str(&opts,6,"room-test"); pb_msg(&ticket,6,&opts); pb_msg(&req,2,&ticket);
  PB out=call(SVC "CreateGameSessionCreationTicket",req,0); char name[96]; pb_getstr(out.p,out.n,1,name,sizeof name); free(out.p);
  PB track={0}; pb_str(&track,1,name); void* h=npln_stream_open(SVC "TrackGameSessionCreationTicket",track.p,track.n); free(track.p); assert(h);
  int fin=0; out=(PB){0}; assert(npln_stream_poll(h,&out.p,&out.n,&fin)==1 && fin); PB s=sub(&out,6);
  pb_getstr(s.p,s.n,1,room,cap); assert(*room); free(out.p); npln_stream_close(h);
}
static void join(const char* token,const char* room,const char* pw,int expected,char* slot,size_t cap){
  npln_set_caller(token); PB req={0},user={0}; pb_str(&req,1,room); pb_str(&req,2,pw); pb_str(&user,1,CURRENT); pb_msg(&req,3,&user);
  PB out=call(SVC "JoinGameSession",req,expected);
  if(slot){ PB m=sub(&out,1); pb_getstr(m.p,m.n,2,slot,cap); assert(*slot); }
  free(out.p);
}
int main(void){
  char host[1600],guest[1600],third[1600],room[96],slot[160],again[160];
  login("host",host,sizeof host); login("guest",guest,sizeof guest); login("third",third,sizeof third);
  make_room(host,room,sizeof room);
  join(guest,room,"wrong",7,NULL,0); join(guest,room,"room-test",0,slot,sizeof slot);
  join(third,room,"room-test",9,NULL,0); join(guest,room,"wrong",7,NULL,0);
  /* A reconnect must not republish the host's live Gamesync room data. */
  GDoc* live=gd_find("docs/__gs/s"); assert(live); i64 old_time=live->ut; int old_ns=live->un;
  join(guest,room,"room-test",0,again,sizeof again); assert(!strcmp(slot,again));
  assert(live->ut==old_time && live->un==old_ns);
  PB group={0},self={0},other={0}; pb_str(&group,1,room); pb_str(&group,2,"room-test");
  pb_str(&self,1,CURRENT); pb_msg(&group,3,&self); pb_str(&other,1,"tenants/test/users/new");
  pb_msg(&group,3,&other); PB denied=call(SVC "JoinGameSession",group,9); free(denied.p);
  join(third,room,"room-test",9,NULL,0);
  npln_set_caller(host); PB req={0}; pb_str(&req,1,room); PB roster=call(SVC "GetGameSession",req,0);
  size_t pos=0,n; const u8* p; int count=0;
  while(pb_next(roster.p,roster.n,12,&pos,&p,&n)) count++;
  assert(count==2); free(roster.p); puts("room rejoin: same slot, capacity and password preserved"); return 0;
}
