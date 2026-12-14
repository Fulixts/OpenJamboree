/* SwitchRecomp - Copyright 2026 MZ Labs. AGPL v3; see LICENSE.txt and NOTICE.txt.
   Synthetic players, the production room RPCs, no sockets, secrets or game files. */
#include <assert.h>
#include "../../runtime/npln.c"

#define SVC "/nn.npln.matchmaking.v1.GameSessionService/"
#define AUTH "/nn.npln.auth.v1.Auth/"
#define GSYNC "/nn.npln.gamesync.v1.Gamesync/"
#define CURRENT "tenants/current/users/current"

static const char* test_capacity="2";
const char* ini_value(const char* k,const char* fallback){ return strcmp(k,"online_match_size")?fallback:test_capacity; }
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
typedef struct { char slot[160], sync[240]; } Seat;
static void read_seat(PB* reply,unsigned field,Seat* seat){
  PB m=sub(reply,field), q={0}; char ticket[1600];
  pb_getstr(m.p,m.n,2,seat->slot,sizeof seat->slot); pb_getstr(m.p,m.n,3,ticket,sizeof ticket);
  assert(*seat->slot && *ticket); pb_str(&q,1,seat->slot); pb_str(&q,2,ticket);
  PB out=call(GSYNC "IssueToken",q,0), tok=sub(&out,1);
  pb_getstr(tok.p,tok.n,2,seat->sync,sizeof seat->sync); assert(*seat->sync); free(out.p);
}
static void make_room(const char* token,char* room,size_t cap,Seat* seat){
  npln_set_caller(token); PB req={0},ticket={0},user={0},opts={0};
  pb_str(&req,1,"tenants/current"); pb_str(&ticket,2,"BqP4MatchmakingConfigs");
  pb_str(&user,1,CURRENT); pb_msg(&ticket,3,&user); pb_str(&opts,6,"room-test"); pb_msg(&ticket,6,&opts); pb_msg(&req,2,&ticket);
  PB out=call(SVC "CreateGameSessionCreationTicket",req,0); char name[96]; pb_getstr(out.p,out.n,1,name,sizeof name); free(out.p);
  PB track={0}; pb_str(&track,1,name); void* h=npln_stream_open(SVC "TrackGameSessionCreationTicket",track.p,track.n); free(track.p); assert(h);
  int fin=0; out=(PB){0}; assert(npln_stream_poll(h,&out.p,&out.n,&fin)==1 && fin); PB s=sub(&out,6);
  pb_getstr(s.p,s.n,1,room,cap); assert(*room); if(seat) read_seat(&out,5,seat); free(out.p); npln_stream_close(h);
}
static void join(const char* token,const char* room,const char* pw,int expected,Seat* seat){
  npln_set_caller(token); PB req={0},user={0}; pb_str(&req,1,room); pb_str(&req,2,pw); pb_str(&user,1,CURRENT); pb_msg(&req,3,&user);
  PB out=call(SVC "JoinGameSession",req,expected);
  if(seat) read_seat(&out,1,seat);
  free(out.p);
}
/* What a seated client actually reads. Plaza admission requires both cp and ip (port notes, bug 40);
   a host starting the party legitimately closes both. These are not the advertised vacancy count. */
static u64 state_number(const Seat* seat,const char* key,unsigned value_field){
  npln_set_caller(seat->sync); PB q={0}; pb_str(&q,1,"docs/__gs/s");
  PB doc=call(GSYNC "GetDocument",q,0), m=sub(&doc,2);
  size_t pos=0,n; const u8* p; u64 val=0; int found=0;
  while(pb_next(m.p,m.n,1,&pos,&p,&n)){
    char name[48]; pb_getstr(p,n,1,name,sizeof name);
    if(!strcmp(name,key)){ PB entry={(u8*)p,n,0}, v=sub(&entry,2);
      found=pb_get(v.p,v.n,value_field,NULL,NULL,&val); break; }
  }
  free(doc.p); assert(found); return val;
}
static void owner_writes(const Seat* owner,PB* fields){
  npln_set_caller(owner->sync); PB doc={0},upd={0},op={0},q={0};
  pb_str(&doc,1,"docs/__gs/m"); pb_msg(&doc,2,fields); pb_msg(&upd,1,&doc);
  pb_msg(&op,1,&upd); pb_msg(&q,1,&op); PB ack=call(GSYNC "WriteDocuments",q,0); free(ack.p);
}
static void* watch_admission(const Seat* owner,const char* member_doc){
  npln_set_caller(owner->sync); void* w=npln_bidi_open(GSYNC "KeepUserSession"); assert(w);
  PB q={0},upd={0},target={0},names={0}; pb_str(&target,1,"userSessions/current/targets/1");
  pb_str(&names,1,member_doc); pb_str(&names,1,"docs/__gs/s"); pb_msg(&target,2,&names);
  pb_msg(&upd,1,&target); pb_msg(&q,3,&upd); npln_bidi_msg(w,q.p,q.n); free(q.p);
  PB out={0}; int fin=0; while(npln_stream_poll(w,&out.p,&out.n,&fin)) free(out.p); /* initial snapshot */
  return w;
}
static void expect_watch(void* w,const char* member,int want_user,int want_state){
  PB out={0}; int fin=0, user_seen=0, state_seen=0;
  while(npln_stream_poll(w,&out.p,&out.n,&fin)){
    PB change=sub(&out,2),doc=sub(&change,3); char name[120]; pb_getstr(doc.p,doc.n,1,name,sizeof name);
    if(!strcmp(name,member)) user_seen++; if(!strcmp(name,"docs/__gs/s")) state_seen++; free(out.p);
  }
  assert(user_seen==want_user && state_seen==want_state && !fin);
}
static void room_switch(const char* host,const char* guest,const char* other,const char* fourth,int limit){
  char first[96]="", outside[1600]; test_capacity=limit==2? "2" : "4";
  login("waiting-player",outside,sizeof outside);
  for(int round=0; round<2; ++round){
    /* Two fresh rooms; swap host and guest. A stale replay of the first room cannot pass. */
    const char* a=round? guest : host; const char* b=round? host : guest;
    char room[96]; Seat owner,joiner;
    make_room(a,room,sizeof room,&owner);
    assert(strcmp(room,first)); if(!round) snprintf(first,sizeof first,"%s",room);
    assert(state_number(&owner,"cp",2)==1 && state_number(&owner,"ip",2)==1 && state_number(&owner,"bfmin",3)==2);
    PB cfg={0}; kv_int(&cfg,"bfmin",1); owner_writes(&owner,&cfg);
    if(limit==4){ join(other,room,"room-test",0,NULL); join(fourth,room,"room-test",0,NULL); }
    const char* member=limit==2?"docs/__us/01":"docs/__us/03"; void* watch=watch_admission(&owner,member);
    join(b,room,"room-test",0,&joiner);
    assert(state_number(&joiner,"cp",2)==1 && state_number(&joiner,"ip",2)==1);
    assert(state_number(&joiner,"bfmin",3)==1); /* a roster change must not replace live host fields */
    expect_watch(watch,member,1,0); /* roster update still delivered; unchanged room state was not republished */
    join(outside,room,"room-test",9,NULL); /* genuinely full even while the seated player is admitted */
    npln_set_caller(outside); PB query={0}; pb_str(&query,1,"tenants/current");
    PB listed=call(SVC "QueryGameSessions",query,0); size_t pos=0,len; const u8* entry;
    while(pb_next(listed.p,listed.n,1,&pos,&entry,&len)){
      char found[96]; pb_getstr(entry,len,1,found,sizeof found); assert(strcmp(found,room));
    }
    free(listed.p);
    npln_set_caller(a); PB named={0}; pb_str(&named,1,room);
    PB result=call(SVC "GetGameSession",named,0); u64 size=0,used=0,accepts=0;
    assert(pb_get(result.p,result.n,2,NULL,NULL,&size) && size==(u64)limit);
    assert(pb_get(result.p,result.n,3,NULL,NULL,&used) && used==size);
    pb_get(result.p,result.n,4,NULL,NULL,&accepts); assert(!accepts); free(result.p);
    kv_bool(&cfg,"cp",0); kv_bool(&cfg,"ip",0); owner_writes(&owner,&cfg);
    expect_watch(watch,member,0,1); npln_stream_close(watch);
    join(b,room,"room-test",0,&joiner);
    assert(state_number(&joiner,"cp",2)==0 && state_number(&joiner,"ip",2)==0);
  }
}
/* Worldwide tickets can also carry BqP4. Matching two searchers is not a direct plaza join. */
static void worldwide_control(void){
  const char* create="/nn.npln.matchmaking.v1.Matchmaker/CreateMatchmakingTicket";
  const char* track="/nn.npln.matchmaking.v1.Matchmaker/TrackMatchmakingTicket";
  char auth[2][1600],ticket[2][96]; test_capacity="2";
  login("world-1",auth[0],sizeof auth[0]); login("world-2",auth[1],sizeof auth[1]);
  for(int i=0;i<2;i++){
    npln_set_caller(auth[i]); PB q={0},t={0},def={0};
    pb_str(&q,1,"tenants/current"); pb_str(&t,2,"BqP4MatchmakingConfigs");
    pb_str(&def,1,CURRENT); pb_msg(&t,4,&def); pb_msg(&q,2,&t);
    PB out=call(create,q,0); pb_getstr(out.p,out.n,1,ticket[i],sizeof ticket[i]); free(out.p);
  }
  for(int i=0;i<2;i++){
    npln_set_caller(auth[i]); PB q={0},out={0}; pb_str(&q,1,ticket[i]);
    void* h=npln_stream_open(track,q.p,q.n); free(q.p); assert(h);
    int fin=0; assert(npln_stream_poll(h,&out.p,&out.n,&fin)==1 && fin);
    Seat seat; read_seat(&out,6,&seat); free(out.p); npln_stream_close(h);
    assert(state_number(&seat,"cp",2)==0 && state_number(&seat,"ip",2)==1);
  }
}
int main(void){
  char host[1600],guest[1600],third[1600],room[96]; Seat seat,again;
  login("host",host,sizeof host); login("guest",guest,sizeof guest); login("third",third,sizeof third);
  make_room(host,room,sizeof room,NULL);
  join(guest,room,"wrong",7,NULL); join(guest,room,"room-test",0,&seat);
  join(third,room,"room-test",9,NULL); join(guest,room,"wrong",7,NULL);
  /* A reconnect must not republish the host's live Gamesync room data. */
  GDoc* live=gd_find("docs/__gs/s"); assert(live); i64 old_time=live->ut; int old_ns=live->un;
  join(guest,room,"room-test",0,&again); assert(!strcmp(seat.slot,again.slot));
  assert(live->ut==old_time && live->un==old_ns);
  PB group={0},self={0},other={0}; pb_str(&group,1,room); pb_str(&group,2,"room-test");
  pb_str(&self,1,CURRENT); pb_msg(&group,3,&self); pb_str(&other,1,"tenants/test/users/new");
  pb_msg(&group,3,&other); PB denied=call(SVC "JoinGameSession",group,9); free(denied.p);
  join(third,room,"room-test",9,NULL);
  npln_set_caller(host); PB req={0}; pb_str(&req,1,room); PB roster=call(SVC "GetGameSession",req,0);
  size_t pos=0,n; const u8* p; int count=0;
  while(pb_next(roster.p,roster.n,12,&pos,&p,&n)) count++;
  assert(count==2); free(roster.p);
  char fourth[1600]; login("fourth",fourth,sizeof fourth);
  worldwide_control();
  room_switch(host,guest,third,fourth,2); room_switch(host,guest,third,fourth,4);
  puts("room rejoin / switch: last seat, admission, host state, password and capacity preserved"); return 0;
}
