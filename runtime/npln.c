/* OpenJamboree online play: the NPLN services the host's built-in server answers (online.c carries them over
   TLS + HTTP/2 + gRPC). Message layouts are the .proto files kinnay rebuilt in NPLN-Protocols (latest/), checked
   against the calls the game makes (docs/ONLINE_SPEC.md). A small protobuf codec is enough: these are flat messages.

   npln_call(path, request, n, &status, &out, &outn): 0 = handled (status is the grpc-status, out the response
   message, owned by the caller), -1 = unknown method (the server answers UNIMPLEMENTED and logs it). */
#include "rt.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
extern const char* ini_value(const char*, const char*);

/* ============================================================ protobuf */
typedef struct { u8* p; size_t n, cap; } PB;
static void pb_need(PB* b, size_t k){ if(b->n+k>b->cap){ b->cap=(b->n+k)*2+64; b->p=realloc(b->p,b->cap); } }
static void pb_varint(PB* b, u64 v){ pb_need(b,10); do{ u8 c=(u8)(v&0x7F); v>>=7; if(v) c|=0x80; b->p[b->n++]=c; }while(v); }
static void pb_key(PB* b, u32 field, u32 wt){ pb_varint(b,((u64)field<<3)|wt); }
static void pb_bytes(PB* b, u32 field, const void* d, size_t n){ pb_key(b,field,2); pb_varint(b,n); pb_need(b,n); memcpy(b->p+b->n,d,n); b->n+=n; }
static void pb_str(PB* b, u32 field, const char* s){ if(s && *s) pb_bytes(b,field,s,strlen(s)); }
static void pb_int(PB* b, u32 field, u64 v){ if(v){ pb_key(b,field,0); pb_varint(b,v); } }
static void pb_msg(PB* b, u32 field, PB* m){ pb_bytes(b,field,m->p? m->p : (u8*)"",m->n); free(m->p); m->p=NULL; m->n=m->cap=0; }
/* google.protobuf.Timestamp / Duration: {int64 seconds = 1; int32 nanos = 2} */
static void pb_seconds(PB* b, u32 field, i64 s){ PB t={0}; pb_int(&t,1,(u64)s); pb_msg(b,field,&t); }

/* reads field `want` (first occurrence) of a length-delimited or varint kind; returns 1 if found */
static int pb_get(const u8* p, size_t n, u32 want, const u8** d, size_t* dn, u64* v){
  size_t o=0;
  while(o<n){
    u64 key=0; int sh=0; while(o<n){ u8 c=p[o++]; key|=(u64)(c&0x7F)<<sh; if(!(c&0x80)) break; sh+=7; }
    u32 f=(u32)(key>>3), wt=(u32)(key&7);
    if(wt==0){ u64 x=0; sh=0; while(o<n){ u8 c=p[o++]; x|=(u64)(c&0x7F)<<sh; if(!(c&0x80)) break; sh+=7; } if(f==want){ if(v) *v=x; return 1; } }
    else if(wt==2){ u64 l=0; sh=0; while(o<n){ u8 c=p[o++]; l|=(u64)(c&0x7F)<<sh; if(!(c&0x80)) break; sh+=7; } if(o+l>n) return 0; if(f==want){ *d=p+o; *dn=(size_t)l; return 1; } o+=(size_t)l; }
    else if(wt==1) o+=8; else if(wt==5) o+=4; else return 0; }
  return 0; }
/* iterates the occurrences of length-delimited field `want`: call with *o=0, returns 0 at the end */
static int pb_next(const u8* p, size_t n, u32 want, size_t* o, const u8** d, size_t* dn){
  while(*o<n){
    u64 key=0; int sh=0; while(*o<n){ u8 c=p[(*o)++]; key|=(u64)(c&0x7F)<<sh; if(!(c&0x80)) break; sh+=7; }
    u32 f=(u32)(key>>3), wt=(u32)(key&7);
    if(wt==0){ while(*o<n && (p[(*o)++]&0x80)); }
    else if(wt==2){ u64 l=0; sh=0; while(*o<n){ u8 c=p[(*o)++]; l|=(u64)(c&0x7F)<<sh; if(!(c&0x80)) break; sh+=7; } if(*o+l>n) return 0; if(f==want){ *d=p+*o; *dn=(size_t)l; *o+=(size_t)l; return 1; } *o+=(size_t)l; }
    else if(wt==1) *o+=8; else if(wt==5) *o+=4; else return 0; }
  return 0; }
static void pb_getstr(const u8* p, size_t n, u32 f, char* out, size_t cap){ const u8* d; size_t dn; out[0]=0;
  if(pb_get(p,n,f,&d,&dn,NULL)){ if(dn>=cap) dn=cap-1; memcpy(out,d,dn); out[dn]=0; } }

/* ============================================================ users (in memory, on the host) */
/* a player is identified by the NSA id token their PC sends (acc's placeholder JWT carries a per-PC subject);
   the hash of the token's payload names the user, so the same PC always gets the same user */
static u64 fnv(const void* d, size_t n){ const u8* p=d; u64 h=1469598103934665603ull; for(size_t i=0;i<n;i++){ h^=p[i]; h*=1099511628211ull; } return h; }
static int b64v(char c){ return c>='A'&&c<='Z'? c-'A' : c>='a'&&c<='z'? c-'a'+26 : c>='0'&&c<='9'? c-'0'+52 : c=='-'||c=='+'? 62 : c=='_'||c=='/'? 63 : -1; }
/* "sub" of a JWT payload (the base64url part between the two dots), read as hex: the user of an access token, the
   network service account (NSA) id of an id token */
static u64 jwt_sub(const u8* p, size_t n){
  char js[1000]; size_t k=0; u32 acc=0; int bits=0;
  for(size_t i=0;i<n && k<sizeof js-1;i++){ int v=b64v((char)p[i]); if(v<0) break; acc=acc<<6|(u32)v; bits+=6; if(bits>=8){ bits-=8; js[k++]=(char)(acc>>bits); } }
  js[k]=0; const char* sb=strstr(js,"\"sub\":\""); return sb? strtoull(sb+7,NULL,16) : 0; }
/* the request's ExternalIdToken {nsa_id_token 1} at field f: the JWT's payload (or the whole token if it is not one) */
static const u8* token_payload(const u8* req, size_t n, u32 f, size_t* pn){
  const u8* t; size_t tn; const u8* s; size_t sn;
  if(!pb_get(req,n,f,&t,&tn,NULL) || !pb_get(t,tn,1,&s,&sn,NULL)) return NULL;
  const u8* dot=memchr(s,'.',sn); if(dot){ const u8* p=dot+1; const u8* e=memchr(p,'.',sn-(p-s)); if(e){ *pn=(size_t)(e-p); return p; } }
  *pn=sn; return s; }
static u64 token_user(const u8* req, size_t n, u32 f){ size_t pn; const u8* p=token_payload(req,n,f,&pn); return p? fnv(p,pn) | 1 : 1; }
static u64 token_nsa(const u8* req, size_t n, u32 f){ size_t pn; const u8* p=token_payload(req,n,f,&pn); return p? jwt_sub(p,pn) : 0; }
static void nu_note(u64 id, u64 nsa);   /* the friends service's list of users (below) */

static void user_msg(PB* out, const char* tenant, u64 id){
  char name[200], acct[64]; time_t now=time(NULL);
  snprintf(name,sizeof name,"%s/users/%016llx",*tenant? tenant : "tenants/t-adf89f68-lp1",(unsigned long long)id);
  snprintf(acct,sizeof acct,"accounts/%016llx",(unsigned long long)id);
  pb_str(out,1,name); pb_str(out,2,acct); pb_seconds(out,3,(i64)now-86400); pb_seconds(out,4,(i64)now);
  pb_int(out,5,id & 0x7FFFFFFFFFFFull); }

static void b64u(const u8* d, size_t n, char* o){
  static const char t[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_"; size_t k=0;
  for(size_t i=0;i<n;i+=3){ u32 v=(u32)d[i]<<16 | (i+1<n? (u32)d[i+1]<<8 : 0) | (i+2<n? d[i+2] : 0);
    o[k++]=t[v>>18&63]; o[k++]=t[v>>12&63]; if(i+1<n) o[k++]=t[v>>6&63]; if(i+2<n) o[k++]=t[v&63]; }
  o[k]=0; }
/* NPLN access tokens are ES256 JWTs whose payload names the user (sub) and tenant (npln.tid); the game's SDK reads
   them to know which user it is, so ours have that shape too (with a placeholder signature: only our server checks
   them, and it only reads sub back) */
static void npln_jwt(char* o, size_t cap, u64 id, const char* kind){
  char js[600], body[900]; long long now=(long long)time(NULL);
  snprintf(js,sizeof js,"{\"exp\":%lld,\"iat\":%lld,\"iss\":\"default iss\",\"sub\":\"%016llx\",\"jti\":\"ojam-%s-%016llx\","
    "\"npln\":{\"aid\":\"%016llx\",\"app_id\":\"0100965017338000\",\"authorization\":{\"allow\":[],\"deny\":[],\"nso_restricted\":false},"
    "\"ext_id\":\"%016llx\",\"ext_id_type\":\"nsa\",\"tid\":\"t-adf89f68-lp1\"}}",
    now+28800,now,(unsigned long long)id,kind,(unsigned long long)id,(unsigned long long)id,(unsigned long long)id);
  b64u((const u8*)js,strlen(js),body);
  snprintf(o,cap,"eyJhbGciOiJFUzI1NiIsImprdSI6Imp3a1NldHMvbnBsbiBBY2Nlc3NUb2tlbiIsImtpZCI6Im9qYW0ifQ.%s.b2phbS1zaWduYXR1cmU",body); }
static void token_msg(PB* out, const char* user, u64 id){
  char a[1200], r[1200]; npln_jwt(a,sizeof a,id,"access"); npln_jwt(r,sizeof r,id,"refresh");
  pb_str(out,1,user); pb_str(out,2,a); pb_str(out,3,r); pb_seconds(out,4,28800); }

static u64 user_from_name(const char* s){ const char* u=strstr(s,"/users/"); return u? strtoull(u+7,NULL,16) : 1; }

/* ============================================================ nn.npln.auth.v1.Auth */
static int auth(const char* m, const u8* q, size_t n, PB* out){
  char tenant[160];
  if(!strcmp(m,"CreateUser")){ pb_getstr(q,n,1,tenant,sizeof tenant); u64 id=token_user(q,n,3); nu_note(id,token_nsa(q,n,3)); user_msg(out,tenant,id);
    LOG("online: auth CreateUser -> user %016llx\n",(unsigned long long)id); return 0; }
  if(!strcmp(m,"ListUsers")){ pb_getstr(q,n,1,tenant,sizeof tenant); PB u={0}; user_msg(&u,tenant,1); /* no token here: answered by CreateUser */
    (void)u; free(u.p); return 0; }                                                       /* empty list: the game then creates its user */
  if(!strcmp(m,"IssueToken")){ char user[200]; pb_getstr(q,n,1,user,sizeof user); u64 id= *user? user_from_name(user) : token_user(q,n,2); nu_note(id,token_nsa(q,n,2));
    if(!*user) snprintf(user,sizeof user,"tenants/t-adf89f68-lp1/users/%016llx",(unsigned long long)id);
    PB t={0}; token_msg(&t,user,id); pb_msg(out,1,&t); LOG("online: auth IssueToken for %s\n",user); return 0; }
  if(!strcmp(m,"RefreshToken")){ char user[200]; pb_getstr(q,n,1,user,sizeof user); PB t={0}; token_msg(&t,user,user_from_name(user)); pb_msg(out,1,&t); return 0; }
  if(!strcmp(m,"IssuePrearrangedUserToken")){ pb_getstr(q,n,1,tenant,sizeof tenant); u64 v=0; const u8* d; size_t dn; pb_get(q,n,2,&d,&dn,&v);
    u64 id=token_user(q,n,3) ^ (v*0x9E3779B97F4A7C15ull); nu_note(id,token_nsa(q,n,3)); PB u={0}; user_msg(&u,tenant,id); pb_msg(out,1,&u);
    char user[200]; snprintf(user,sizeof user,"%s/users/%016llx",*tenant? tenant : "tenants/t-adf89f68-lp1",(unsigned long long)id);
    PB t={0}; token_msg(&t,user,id); pb_msg(out,2,&t); return 0; }
  if(!strcmp(m,"ValidateToken") || !strcmp(m,"DeleteUser")) return 0;
  return -1; }

/* ============================================================ nn.npln.ugcstore.v1.Ugcstore
   documents (the player's saved online data) live in memory on the host: name -> serialized Document. a document
   nobody wrote yet is NOT_FOUND (5), which is what a new player gets from Nintendo too */
typedef struct Doc { char name[200]; u8* data; size_t n; struct Doc* next; } Doc;
static Doc* g_docs; static PMutex g_doclk; static int g_doclk_init;
static void doclk(void){ if(!g_doclk_init){ pm_init(&g_doclk); g_doclk_init=1; } pm_lock(&g_doclk); }
static int ugcstore(const char* m, const u8* q, size_t n, PB* out){
  if(!strcmp(m,"GetDocument")){ char name[200]; pb_getstr(q,n,1,name,sizeof name);
    doclk(); Doc* d=g_docs; while(d && strcmp(d->name,name)) d=d->next;
    if(d){ pb_need(out,d->n); memcpy(out->p,d->data,d->n); out->n=d->n; } pm_unlock(&g_doclk);
    LOG("online: ugcstore GetDocument %s -> %s\n",name,d? "found" : "not found");
    return d? 0 : 5; }
  if(!strcmp(m,"CommitDocuments")){
    size_t o=0; const u8* op; size_t opn; int nops=0; i64 now=(i64)time(NULL);
    while(pb_next(q,n,2,&o,&op,&opn)){
      const u8* r; size_t rn; const u8* doc; size_t dn; char name[200];
      if(pb_get(op,opn,1,&r,&rn,NULL) && pb_get(r,rn,1,&doc,&dn,NULL)){          /* update_document.document */
        pb_getstr(doc,dn,1,name,sizeof name);
        PB nd={0}; pb_need(&nd,dn); memcpy(nd.p,doc,dn); nd.n=dn; pb_seconds(&nd,4,now);   /* stamp update_time */
        doclk(); Doc* d=g_docs; while(d && strcmp(d->name,name)) d=d->next;
        if(!d){ d=calloc(1,sizeof *d); snprintf(d->name,sizeof d->name,"%s",name); d->next=g_docs; g_docs=d; }
        free(d->data); d->data=nd.p; d->n=nd.n; pm_unlock(&g_doclk);
        LOG("online: ugcstore wrote %s (%u bytes)\n",name,(unsigned)dn); }
      else if(pb_get(op,opn,2,&r,&rn,NULL)){                                         /* delete_document */
        pb_getstr(r,rn,1,name,sizeof name);
        doclk(); for(Doc** pp=&g_docs;*pp;pp=&(*pp)->next) if(!strcmp((*pp)->name,name)){ Doc* d=*pp; *pp=d->next; free(d->data); free(d); break; } pm_unlock(&g_doclk);
        LOG("online: ugcstore deleted %s\n",name); }
      PB wr={0}; pb_seconds(&wr,1,now); pb_msg(out,1,&wr); nops++; }
    pb_seconds(out,2,now);
    return 0; }
  return -1; }

/* who is calling: the access token of the call's "authorization: Bearer <jwt>" header (one per thread,
   online.c sets it before each call). requests name their own user "tenants/current/users/current" */
#ifdef _MSC_VER
static __declspec(thread) u64 t_caller;
#else
static __thread u64 t_caller;
#endif
/* the user id: "sub" in the access token's payload */
static char t_gs[48];   /* the Gamesync user session of the call ("userSessions/00"), from its token */
void npln_set_caller(const char* a){
  t_caller=0; t_gs[0]=0; if(!a) return;
  { const char* g=strstr(a,"ojam-gs-"); if(g){ snprintf(t_gs,sizeof t_gs,"%s",g+8); return; } }
  const char* p=strchr(a,'.'); if(!p) return; p++; const char* e=strchr(p,'.'); if(!e) return;
  t_caller=jwt_sub((const u8*)p,(size_t)(e-p)); }
static void real_user(char* u, size_t cap){
  if(t_caller && (!*u || strstr(u,"/users/current"))) snprintf(u,cap,"tenants/t-adf89f68-lp1/users/%016llx",(unsigned long long)t_caller); }

/* ============================================================ nn.npln.matchmaking.v1 (GameSessionService, Matchmaker)
   the host is the matchmaker for every PC that connects to it. the game first looks for a room with a
   MatchmakingTicket and, when none turns up, makes its own with a GameSessionCreationTicket and waits in it as the
   room owner. so: a creation ticket succeeds at once with a session holding only its creator; a matchmaking ticket
   joins the oldest session of the same matchmaking_config that still has room (online_match_size players, 4 by
   default) or times out after online_search_wait seconds. the players then reach each other through Pia, peer to
   peer; the session only lists them. */
#define MM_USERS 8
typedef struct Ticket {
  int kind;                                                                    /* 0 creation, 1 matchmaking */
  char name[96], config[160], parent[96], backfill[96], pw[64];
  u8* props; size_t propn;                                                     /* creation: game_session.properties, raw; pw its password */
  u8* defs[MM_USERS]; size_t defn[MM_USERS]; char user[MM_USERS][120]; int nu;   /* user_definitions, raw */
  int state; i64 born; int session;   /* creation: 1 pending 2 succeeded 3 cancelled; matchmaking: 1 searching 3 succeeded 4 timed out 6 cancelled */
  struct Ticket* next; } Ticket;
typedef struct Session { int id; char name[96], config[160], pw[64]; u8* props; size_t propn; char user[MM_USERS][120]; u8* defs[MM_USERS]; size_t defn[MM_USERS]; int nu; i64 born; struct Session* next; } Session;
static Ticket* g_tk; static Session* g_ss; static int g_tkid=0x100, g_ssid=0x100; static PMutex g_mmlk; static int g_mmlk_init;
static void mmlk(void){ if(!g_mmlk_init){ pm_init(&g_mmlk); g_mmlk_init=1; } pm_lock(&g_mmlk); }
static int mm_size(void){ int k=atoi(ini_value("online_match_size","4")); return k<1? 1 : k>MM_USERS? MM_USERS : k; }
static int mm_wait(void){ return atoi(ini_value("online_search_wait","120")); }

/* every user the host has seen (g_mmlk): id, NSA id from its id token, and whether it called Friends/ActivateUser.
   g_nu_gen changes whenever the active set does, so friend streams know to resend */
typedef struct { u64 id, nsa; int active; } NUser;
static NUser g_nu[64]; static int g_nnu, g_nu_gen;
static NUser* nu_get(u64 id, int make){
  for(int i=0;i<g_nnu;i++) if(g_nu[i].id==id) return &g_nu[i];
  if(!make || !id || g_nnu>=64) return NULL;
  g_nu[g_nnu].id=id; g_nu[g_nnu].nsa=0; g_nu[g_nnu].active=0; return &g_nu[g_nnu++]; }
static void nu_note(u64 id, u64 nsa){ mmlk(); NUser* u=nu_get(id,1); if(u && nsa) u->nsa=nsa; pm_unlock(&g_mmlk); }

static Ticket* tk_find(const char* name){ for(Ticket* t=g_tk;t;t=t->next) if(!strcmp(t->name,name)) return t; return NULL; }
static Session* ss_find(const char* name){ for(Session* s=g_ss;s;s=s->next) if(!strcmp(s->name,name)) return s; return NULL; }
static Session* ss_id(int id){ for(Session* s=g_ss;s;s=s->next) if(s->id==id) return s; return NULL; }
static int ss_plaza_group(const Session* s){ return s && strstr(s->config,"BqP4"); }
static int ss_has(const Session* s, const char* user){ for(int i=0;i<s->nu;i++) if(!strcmp(s->user[i],user)) return 1; return 0; }
static void ss_add(Session* s, const Ticket* t){
  for(int i=0;i<t->nu && s->nu<MM_USERS;i++){ if(ss_has(s,t->user[i])) continue;
    snprintf(s->user[s->nu],sizeof s->user[0],"%s",t->user[i]);
    s->defs[s->nu]=malloc(t->defn[i]+1); memcpy(s->defs[s->nu],t->defs[i],t->defn[i]); s->defn[s->nu]=t->defn[i]; s->nu++; } }

/* the room takes the searchers' attributes as its properties (nn.npln.common.MapValue: repeated KeyValue {1 key,
   2 Value} at field 1): a matchmaker only places players in a room of the mode they asked for, and the game checks
   the room's gameMode against its own after joining. keys the room already has are replaced, others added */
static int kv_key(const u8* kv, size_t n, char* key, size_t cap){ pb_getstr(kv,n,1,key,cap); return *key!=0; }
static void props_merge(Session* s, const u8* def, size_t dn){
  const u8* at; size_t an; if(!pb_get(def,dn,2,&at,&an,NULL)) return;           /* UserDefinition.attributes */
  PB out={0}; size_t o=0; const u8* kv; size_t kn; char key[64];
  /* keep the room's own entries the attributes do not name */
  while(s->propn && pb_next(s->props,s->propn,1,&o,&kv,&kn)){
    if(!kv_key(kv,kn,key,sizeof key)) continue;
    size_t o2=0; const u8* kv2; size_t kn2; char k2[64]; int dup=0;
    while(pb_next(at,an,1,&o2,&kv2,&kn2)) if(kv_key(kv2,kn2,k2,sizeof k2) && !strcmp(k2,key)) dup=1;
    if(!dup) pb_bytes(&out,1,kv,kn); }
  o=0; while(pb_next(at,an,1,&o,&kv,&kn)){ pb_bytes(&out,1,kv,kn); if(kv_key(kv,kn,key,sizeof key)) LOG("online: room %s takes %s from the search\n",s->name,key); }
  free(s->props); s->props=out.p; s->propn=out.n; }

static void gs_room_docs(const Session* s, int direct_join);   /* Gamesync: the user session documents of a room (below) */

/* settles pending tickets (lock held; called from every stream poll) */
static void mm_tick(void){
  i64 now=(i64)time(NULL);
  for(Ticket* t=g_tk;t;t=t->next){ if(t->state!=1) continue;
    if(t->kind==0){
      Session* s=calloc(1,sizeof *s); s->id=g_ssid++; s->born=now; snprintf(s->config,sizeof s->config,"%s",t->config);
      snprintf(s->name,sizeof s->name,"%s/gameSessions/%08x",*t->parent? t->parent : "tenants/current",s->id);
      if(t->propn){ s->props=malloc(t->propn); memcpy(s->props,t->props,t->propn); s->propn=t->propn; }
      snprintf(s->pw,sizeof s->pw,"%s",t->pw); ss_add(s,t); s->next=g_ss; g_ss=s; t->state=2; t->session=s->id; gs_room_docs(s,0);
      LOG("online: matchmaking opened room %s for %s\n",s->name,t->user[0]); continue; }
  }
  /* matchmaking tickets searching with the same config are grouped: at once when they fill a room, or when two or
     more have been searching together for online_match_gather seconds. the room is the one the oldest ticket asks
     to backfill (its own room), else a new one. a ticket alone times out after online_search_wait seconds and the
     game tries again */
  for(Ticket* t=g_tk;t;t=t->next){ if(t->kind!=1 || t->state!=1) continue;
    Ticket* grp[MM_USERS]; int ng=0, users=0; i64 newest=0;
    for(Ticket* u=g_tk;u;u=u->next) if(u->kind==1 && u->state==1 && !strcmp(u->config,t->config) && ng<MM_USERS && users+u->nu<=mm_size()){
      grp[ng++]=u; users+=u->nu; if(u->born>newest) newest=u->born; }
    if(ng<2 && users<mm_size()){ if(now-t->born>=mm_wait()) t->state=4; continue; }
    if(users<mm_size() && now-newest<atoi(ini_value("online_match_gather","3"))) continue;
    Ticket* old=grp[0]; for(int i=1;i<ng;i++) if(grp[i]->born<old->born) old=grp[i];
    Session* s= *old->backfill? ss_find(old->backfill) : NULL;
    if(!s) for(Session* r=g_ss;r;r=r->next) if(r->nu && !strcmp(r->user[0],old->user[0])){ s=r; break; }   /* list is newest first */
    if(s && s->nu+users-1>mm_size()) s=NULL;
    if(!s){ s=calloc(1,sizeof *s); s->id=g_ssid++; s->born=now; snprintf(s->config,sizeof s->config,"%s",t->config);
      snprintf(s->name,sizeof s->name,"%s/gameSessions/%08x",*t->parent? t->parent : "tenants/current",s->id); s->next=g_ss; g_ss=s; }
    if(ng && grp[0]->nu) props_merge(s,grp[0]->defs[0],grp[0]->defn[0]);
    for(int i=0;i<ng;i++){ ss_add(s,grp[i]); grp[i]->state=3; grp[i]->session=s->id; }
    gs_room_docs(s,0);
    LOG("online: matchmaking put %d player(s) in room %s (%d/%d)\n",users,s->name,s->nu,mm_size()); } }

/* a JWT-shaped matchmaking id token (unsigned placeholder signature): the SDK may decode it */
/* the claims carry the user session the way Pia's Gamesync client reads it back (its keys in the game: uid, ussid,
   ucsid, st, att, ltc, tn = user, user session seq id, user connection seq id, status, attributes, latency, team) */
static const char* resource_id(const char* name){
  const char* slash=strrchr(name,'/');
  return slash? slash+1 : name;
}
static void mm_token(char* o, size_t cap, const Session* s, const char* us, const char* user){
  char js[900], body[1300]; i64 now=(i64)time(NULL); int seq=1;
  for(int i=0;i<s->nu;i++) if(!strcmp(s->user[i],user)) seq=i+1;
  const char* uid=resource_id(user);
  snprintf(js,sizeof js,"{\"iss\":\"https://t-adf89f68-lp1.lp1.t.npln.srv.nintendo.net\",\"sub\":\"%s\",\"aud\":\"%s\",\"iat\":%lld,\"exp\":%lld,"
    "\"typ\":\"matchmaking_id_token\",\"game_session\":\"%s\",\"user_session\":\"%s\",\"uid\":\"%s\",\"ussid\":%d,\"ucsid\":%d,\"st\":2,\"tn\":\"\"}",
    user,s->name,(long long)now,(long long)now+86400,s->name,us,uid,seq,seq);
  b64u((const u8*)js,strlen(js),body);
  snprintf(o,cap,"eyJhbGciOiJFUzI1NiIsInR5cCI6IkpXVCJ9.%s.b3BlbmphbWJvcmVlLWxvY2FsLXNpZ25hdHVyZQ",body); }

static void user_session_name(char* o, size_t cap, const Session* s, int i){ snprintf(o,cap,"%s/userSessions/%02x",s->name,i); }
static void user_session_msg(PB* u, const Session* s, int i){ char nm[140]; user_session_name(nm,sizeof nm,s,i);
  pb_str(u,1,nm); pb_str(u,2,s->user[i]); pb_seconds(u,4,s->born); pb_int(u,5,2);
  /* the player's own attributes (_Bex_PlayerNames, _Bex_PlayerNsaIds...): the group list needs them to show the group */
  const u8* at; size_t an; if(s->defs[i] && pb_get(s->defs[i],s->defn[i],2,&at,&an,NULL)) pb_bytes(u,7,at,an); }
/* nn.npln.matchmaking.v1.GameSession */
static void session_msg(PB* out, const Session* s){
  pb_str(out,1,s->name); pb_int(out,2,(u64)mm_size()); pb_int(out,3,(u64)s->nu); pb_int(out,4,s->nu<mm_size());
  pb_int(out,7,2);                                                          /* ACTIVE */
  pb_str(out,8,ini_value("online_gamesync_host","t-adf89f68-lp1.lp1.t.npln.srv.nintendo.net")); pb_int(out,9,443);
  pb_seconds(out,10,s->born);
  if(s->propn) pb_bytes(out,11,s->props,s->propn);
  for(int i=0;i<s->nu;i++){ PB u={0}; user_session_msg(&u,s,i); pb_msg(out,12,&u); } }
/* MatchedUserSession list for the users of one ticket (or all of a session when t is NULL) */
static void matched_msgs(PB* out, u32 field, const Session* s, const Ticket* t){
  for(int i=0;i<s->nu;i++){
    if(t){ int mine=0; for(int k=0;k<t->nu;k++) if(!strcmp(t->user[k],s->user[i])) mine=1; if(!mine) continue; }
    PB m={0}; char nm[140], tok[1200]; user_session_name(nm,sizeof nm,s,i);
    pb_bytes(&m,1,s->defs[i],s->defn[i]); pb_str(&m,2,nm); mm_token(tok,sizeof tok,s,nm,s->user[i]); pb_str(&m,3,tok);
    pb_msg(out,field,&m); } }
/* GameSessionCreationTicket {name 1, config 2, defs 3, state 4, matched 5, session 6} or
   MatchmakingTicket {name 1, config 2, backfill 3, defs 4, state 5, matched 6, session 7} */
static void ticket_msg(PB* out, const Ticket* t){
  int k=t->kind; pb_str(out,1,t->name); pb_str(out,2,t->config);
  for(int i=0;i<t->nu;i++) pb_bytes(out,k? 4 : 3,t->defs[i],t->defn[i]);
  pb_int(out,k? 5 : 4,(u64)t->state);
  Session* s= (t->state==2 && !k) || (t->state==3 && k)? ss_id(t->session) : NULL;
  if(s){ matched_msgs(out,k? 6 : 5,s,t); PB g={0}; session_msg(&g,s); pb_msg(out,k? 7 : 6,&g); } }

/* the UserDefinitions at field `field` of m into t (users, raw definitions) */
static void defs_parse(Ticket* t, const u8* m, size_t n, u32 field){
  size_t o=0; const u8* d; size_t dn;
  while(t->nu<MM_USERS && pb_next(m,n,field,&o,&d,&dn)){
    pb_getstr(d,dn,1,t->user[t->nu],sizeof t->user[0]); real_user(t->user[t->nu],sizeof t->user[0]);
    /* the stored definition names the real user instead of users/current (field 1 comes first) */
    PB nd={0}; pb_str(&nd,1,t->user[t->nu]); size_t skip=0; const u8* f1; size_t f1n;
    if(dn && d[0]==0x0a && pb_get(d,dn,1,&f1,&f1n,NULL)) skip=(size_t)(f1+f1n-d);
    pb_need(&nd,dn-skip); memcpy(nd.p+nd.n,d+skip,dn-skip); nd.n+=dn-skip;
    t->defs[t->nu]=nd.p; t->defn[t->nu]=nd.n; t->nu++; } }
static int ticket_new(int kind, const u8* q, size_t n, PB* out){
  const u8* tk; size_t tn; Ticket* t=calloc(1,sizeof *t); t->kind=kind; pb_getstr(q,n,1,t->parent,sizeof t->parent);
  if(pb_get(q,n,2,&tk,&tn,NULL)){ pb_getstr(tk,tn,2,t->config,sizeof t->config);
    const u8* bf; size_t bn; if(kind && pb_get(tk,tn,3,&bf,&bn,NULL)) pb_getstr(bf,bn,1,t->backfill,sizeof t->backfill);
    const u8* gs; size_t gn; const u8* pr; size_t pn;
    if(!kind && pb_get(tk,tn,6,&gs,&gn,NULL)){ pb_getstr(gs,gn,6,t->pw,sizeof t->pw);   /* game_session.password */
      if(pb_get(gs,gn,11,&pr,&pn,NULL)){ t->props=malloc(pn+1); memcpy(t->props,pr,pn); t->propn=pn; } }
    defs_parse(t,tk,tn,kind? 4 : 3); }
  { static int said; if(said<4){ said++; char hx[3*400+1]={0}; size_t sh= n>400? 400 : n; for(size_t i=0;i<sh;i++) sprintf(hx+i*3,"%02x ",q[i]);
      LOG("online: %s ticket request (%u bytes): %s\n",kind? "matchmaking" : "room",(unsigned)n,hx); } }
  t->state=1; t->born=(i64)time(NULL);
  mmlk(); snprintf(t->name,sizeof t->name,"%s/%s/%08x",*t->parent? t->parent : "tenants/current",kind? "matchmakingTickets" : "gameSessionCreationTickets",g_tkid++);
  t->next=g_tk; g_tk=t; ticket_msg(out,t); pm_unlock(&g_mmlk);
  LOG("online: %s ticket %s for %s, config %s\n",kind? "matchmaking" : "room",t->name,t->nu? t->user[0] : "?",t->config);
  return 0; }

/* the room fits the search properties (MapValue q): an empty string asks nothing (searchWord ""), an integer is a
   mask the room's value must lie in (gameMode: the search sends 0x104ff, a 4-player group has 0x4ff), anything else
   must be equal */
static int props_match(const Session* s, const u8* q, size_t qn){
  size_t o=0; const u8* kv; size_t kn; char key[64];
  while(q && pb_next(q,qn,1,&o,&kv,&kn)){ if(!kv_key(kv,kn,key,sizeof key)) continue;
    const u8* v; size_t vn; u64 qi=0; const u8* sv; size_t svn;
    if(!pb_get(kv,kn,2,&v,&vn,NULL)) continue;
    if(pb_get(v,vn,7,&sv,&svn,NULL) && !svn) continue;
    int hit=0, isint=pb_get(v,vn,3,NULL,NULL,&qi); size_t o2=0; const u8* kv2; size_t kn2; char k2[64];
    while(!hit && s->propn && pb_next(s->props,s->propn,1,&o2,&kv2,&kn2)){
      if(!kv_key(kv2,kn2,k2,sizeof k2) || strcmp(k2,key)) continue;
      const u8* v2; size_t vn2; u64 ri=0;
      if(isint) hit= pb_get(kv2,kn2,2,&v2,&vn2,NULL) && pb_get(v2,vn2,3,NULL,NULL,&ri) && (ri&qi)==ri;
      else hit= kn2==kn && !memcmp(kv2,kv,kn); }
    if(!hit) return 0; }
  return 1; }
/* the alias is the room's own id: the joiner asks GetGameSessionShortAlias for ".../GameSessionShortAliases/<room id>".
   the game parses the capital G collection name; "gameSessionShortAliases" made the host abort */
static void alias_name(const char* gs, char* nm, size_t cap){ const char* id=strrchr(gs,'/'); snprintf(nm,cap,"tenants/current/GameSessionShortAliases/%s",id? id+1 : gs); }
static void hexlog(const char* what, const u8* q, size_t n);
static int gamesession(const char* m, const u8* q, size_t n, PB* out){
  if(!strcmp(m,"ListLatencyMeasurementServers")) return 0;                 /* none: latencies stay empty */
  /* short aliases (the group ID): plaza groups (config BqP4) need one, as the group list asks for each group's and
     shows nothing without it. random-match rooms (BqP1) get none unless online_short_alias=1: answering there stopped
     both players before Pia (problem 14), and without one the game goes on without a room code */
  if(!strcmp(m,"CreateGameSessionShortAlias")){ const u8* a; size_t an; char gs[96]="", nm[128];
    /* {parent 1, game_session_short_alias 2 {game_session 2}} -> GameSessionShortAlias {name 1, game_session 2, expire_time 3} */
    if(pb_get(q,n,2,&a,&an,NULL)) pb_getstr(a,an,2,gs,sizeof gs);
    mmlk(); Session* s=ss_find(gs); int group=ss_plaza_group(s); pm_unlock(&g_mmlk);
    if(!group && !atoi(ini_value("online_short_alias","0"))) return -1;
    alias_name(gs,nm,sizeof nm);
    pb_str(out,1,nm); pb_str(out,2,gs); pb_seconds(out,3,(i64)time(NULL)+3600); LOG("online: short alias %s for %s\n",nm,gs); return 0; }
  if(!strcmp(m,"GetGameSessionShortAlias")){ char want[128], nm[128], gs[96]=""; pb_getstr(q,n,1,want,sizeof want);   /* {name 1} */
    mmlk(); for(Session* s=g_ss;s && !*gs;s=s->next){ alias_name(s->name,nm,sizeof nm); if(!strcmp(nm,want)) snprintf(gs,sizeof gs,"%s",s->name); } pm_unlock(&g_mmlk);
    LOG("online: short alias %s -> %s\n",want,*gs? gs : "no such group");
    if(!*gs) return 5;
    pb_str(out,1,want); pb_str(out,2,gs); pb_seconds(out,3,(i64)time(NULL)+3600); return 0; }
  if(!strcmp(m,"AllocateIceServerSet")){
    /* IceServerSet {name 1, stun_server 2 {host 1, port 2, protocol 3 (1 udp)}, turn_servers 3, ttl 4, update_time 5,
       client_cache_duration 6}: STUN on the host itself (online.c answers Binding requests on online_stun_port) */
    extern u32 online_host_ip(void); u32 ip=online_host_ip(); char host[32]; snprintf(host,sizeof host,"%u.%u.%u.%u",ip>>24,(ip>>16)&255,(ip>>8)&255,ip&255);
    PB st={0}; pb_str(&st,1,host); pb_int(&st,2,(u64)atoi(ini_value("online_stun_port","3478"))); pb_int(&st,3,1);
    /* TurnServer {host 1, port 2, protocol 3, username 4, password 5}: Pia sets up a relay address before it creates its
       network (AttachMeshJob::WaitSetupRelayAddress), so it needs a TURN server too: the same port on the host */
    PB tu={0}; pb_str(&tu,1,host); pb_int(&tu,2,(u64)atoi(ini_value("online_stun_port","3478"))); pb_int(&tu,3,1); pb_str(&tu,4,"ojam"); pb_str(&tu,5,"ojam");
    pb_str(out,1,"tenants/current/iceServerSets/ojam"); pb_msg(out,2,&st); pb_msg(out,3,&tu); pb_seconds(out,4,3600); pb_seconds(out,5,(i64)time(NULL)); pb_seconds(out,6,3600);
    LOG("online: ICE servers: STUN %s\n",host); return 0; }
  if(!strcmp(m,"CreateGameSessionCreationTicket")) return ticket_new(0,q,n,out);
  if(!strcmp(m,"CancelGameSessionCreationTicket")){ char nm[96]; pb_getstr(q,n,1,nm,sizeof nm);
    mmlk(); Ticket* t=tk_find(nm); if(t && t->state==1) t->state=3; pm_unlock(&g_mmlk); LOG("online: room ticket %s cancelled\n",nm); return 0; }
  if(!strcmp(m,"GetGameSession")){ char nm[96]; pb_getstr(q,n,1,nm,sizeof nm);
    mmlk(); Session* s=ss_find(nm); if(s) session_msg(out,s); pm_unlock(&g_mmlk); return s? 0 : 5; }
  if(!strcmp(m,"SyncGameSession")){ const u8* g; size_t gn; char nm[96]="";
    if(pb_get(q,n,1,&g,&gn,NULL)) pb_getstr(g,gn,1,nm,sizeof nm);
    mmlk(); Session* s=ss_find(nm); if(s) for(int i=0;i<s->nu;i++){ PB u={0}; user_session_msg(&u,s,i); pb_msg(out,1,&u); }
    pm_unlock(&g_mmlk); return 0; }
  if(!strcmp(m,"IssueMatchmakingIdToken")){ char nm[96]; pb_getstr(q,n,1,nm,sizeof nm);
    mmlk(); Session* s=ss_find(nm); if(s){ matched_msgs(out,1,s,NULL); PB g={0}; session_msg(&g,s); pb_msg(out,2,&g); } pm_unlock(&g_mmlk); return s? 0 : 5; }
  /* the plaza's online groups (Partida online > Entrar em um grupo): the list is every open room on this host, each
     creator's newest only, that has every property the search names; the friend filter (users) is not needed, as
     everyone here is everyone's friend. QueryGameSessionsRequest {tenant 1, view 2, search config 3, min vacancy 4,
     properties 6, users 7} -> {game_sessions 1} */
  if(!strcmp(m,"QueryGameSessions")){ hexlog("QueryGameSessions request",q,n);
    char me[120]=""; real_user(me,sizeof me); const u8* qp=NULL; size_t qpn=0; pb_get(q,n,6,&qp,&qpn,NULL); int k=0;
    mmlk();
    for(Session* s=g_ss;s;s=s->next){
      if(!s->nu || s->nu>=mm_size() || ss_has(s,me) || !props_match(s,qp,qpn)) continue;
      int older=0; for(Session* r=g_ss;r!=s;r=r->next) if(r->nu && !strcmp(r->user[0],s->user[0])) older=1;   /* newest first */
      if(older) continue;
      PB g={0}; session_msg(&g,s); pb_msg(out,1,&g); k++; }
    pm_unlock(&g_mmlk); LOG("online: group search by %s: %d open group(s)\n",me,k); return 0; }
  /* JoinGameSessionRequest {name 1, password 2, user_definitions 3} -> {matched_user_sessions 1, game_session 2}: the
     players join the room the way grouped searchers do, and the room's Gamesync documents tell the others */
  if(!strcmp(m,"JoinGameSession")){ hexlog("JoinGameSession request",q,n);
    char nm[96], pw[64]; pb_getstr(q,n,1,nm,sizeof nm); pb_getstr(q,n,2,pw,sizeof pw);
    Ticket t; memset(&t,0,sizeof t); t.kind=1; defs_parse(&t,q,n,3);
    char me[120]=""; real_user(me,sizeof me);
    int st=0; mmlk(); Session* s=ss_find(nm);
    /* A retry by one current member takes no slot. Only that caller's own single seat can
       replay; do not treat a group or an unrelated user definition as a reconnect. */
    int retry=s && *me && t.nu==1 && !strcmp(t.user[0],me) && ss_has(s,me);
    if(!s) st=5;                                                            /* NOT_FOUND */
    else if(*s->pw && strcmp(pw,s->pw)) st=7;                               /* PERMISSION_DENIED: wrong password */
    else if(!retry && s->nu+t.nu>mm_size()) st=9;                                     /* FAILED_PRECONDITION: full */
    else {
      if(!retry) ss_add(s,&t);
      matched_msgs(out,1,s,&t); PB g={0}; session_msg(&g,s); pb_msg(out,2,&g);
      if(!retry) gs_room_docs(s,1); /* keep the existing Gamesync state on a pure retry */
    }
    pm_unlock(&g_mmlk);
    LOG("online: %s joins group %s -> %s\n",t.nu? t.user[0] : "?",nm,st==5? "no such group" : st==7? "wrong password" : st==9? "full" : "joined");
    for(int i=0;i<t.nu;i++) free(t.defs[i]);
    return st; }
  if(!strcmp(m,"BatchGetGameSessions")){ size_t o=0; const u8* e; size_t en; mmlk();   /* {parent 1, names 2} -> {game_sessions 1} */
    while(pb_next(q,n,2,&o,&e,&en)){ char nm[96]; size_t l= en<95? en : 95; memcpy(nm,e,l); nm[l]=0; Session* s=ss_find(nm);
      if(s){ PB g={0}; session_msg(&g,s); pb_msg(out,1,&g); } }
    pm_unlock(&g_mmlk); return 0; }
  return -1; }
static int matchmaker(const char* m, const u8* q, size_t n, PB* out){
  if(!strcmp(m,"CreateMatchmakingTicket")) return ticket_new(1,q,n,out);
  if(!strcmp(m,"CancelMatchmakingTicket")){ char nm[96]; pb_getstr(q,n,1,nm,sizeof nm);
    mmlk(); Ticket* t=tk_find(nm); if(t && t->state==1) t->state=6; pm_unlock(&g_mmlk); LOG("online: matchmaking ticket %s cancelled\n",nm); return 0; }
  return -1; }

/* ============================================================ nn.npln.friends.v1.Friends
   on this host everyone is everyone's friend (docs/ONLINE_SPEC.md 3.3): ActivateUser adds the caller, and a user's
   friends are all the other active users except those of its own PC (same NSA id). The plaza's group list asks for
   this before it searches */
static int nu_friend(const NUser* me, const NUser* f){ return f->active && f!=me && !(me && f->nsa && f->nsa==me->nsa); }
/* FriendUser {name 1, friend_user 2, nsa_id 3, relationship 4 {favorite 1, presence_deliverable 2, presence_receivable 3}} */
static void friend_msg(PB* out, u32 field, u64 me, const NUser* f){
  char nm[160], fu[96], ns[20];
  snprintf(nm,sizeof nm,"tenants/t-adf89f68-lp1/users/%016llx/friendUsers/%016llx",(unsigned long long)me,(unsigned long long)f->id);
  snprintf(fu,sizeof fu,"tenants/t-adf89f68-lp1/users/%016llx",(unsigned long long)f->id); snprintf(ns,sizeof ns,"%016llx",(unsigned long long)f->nsa);
  PB m={0}; pb_str(&m,1,nm); pb_str(&m,2,fu); pb_str(&m,3,ns);
  PB r={0}; pb_int(&r,2,1); pb_int(&r,3,1); pb_msg(&m,4,&r); pb_msg(out,field,&m); }
/* SubscribeFriendUsersResponse {friend_accounts 1 {nsa_id 1, users 2}, blocking_accounts 2, keep_alive_interval 3} (g_mmlk held)
   shortcut: one account per friend user; two active users of one PC would be two accounts with the same nsa_id */
static void friend_accounts(PB* out, u64 me){
  NUser* mu=nu_get(me,0);
  for(int i=0;i<g_nnu;i++) if(nu_friend(mu,&g_nu[i])){ PB a={0}; char ns[20]; snprintf(ns,sizeof ns,"%016llx",(unsigned long long)g_nu[i].nsa);
    pb_str(&a,1,ns); friend_msg(&a,2,me,&g_nu[i]); pb_msg(out,1,&a); }
  pb_seconds(out,3,30); }
static int friends(const char* m, const u8* q, size_t n, PB* out){ (void)q; (void)n;
  if(!strcmp(m,"ActivateUser")){ mmlk(); NUser* u=nu_get(t_caller,1); if(u && !u->active){ u->active=1; g_nu_gen++; } pm_unlock(&g_mmlk);
    LOG("online: friends: user %016llx is online\n",(unsigned long long)t_caller); return 0; }
  if(!strcmp(m,"ListFriendUsers")){ int k=0; mmlk(); NUser* me=nu_get(t_caller,0);   /* {parent 1, page_size 2, page_token 3} -> {friend_users 1} */
    for(int i=0;i<g_nnu;i++) if(nu_friend(me,&g_nu[i])){ friend_msg(out,1,t_caller,&g_nu[i]); k++; }
    pm_unlock(&g_mmlk); LOG("online: friends: %d friend(s) for %016llx\n",k,(unsigned long long)t_caller); return 0; }
  if(!strcmp(m,"ListBlockingUsers")) return 0;   /* nobody is blocked */
  return -1; }
/* the NSA ids of the active users but those of console `me`, once each: the console friend list (online.c) */
int npln_friend_nsas(u64 me, u64* out, int max){
  int k=0; mmlk();
  for(int i=0;i<g_nnu && k<max;i++){ u64 a=g_nu[i].nsa; int dup=0;
    if(!g_nu[i].active || !a || a==me) continue;
    for(int j=0;j<k;j++) if(out[j]==a) dup=1;
    if(!dup) out[k++]=a; }
  pm_unlock(&g_mmlk); return k; }

/* server streams (Track*Ticket): the ticket now, then again whenever its state changes; the stream ends after a
   final state. SubscribeFriendUsers: the friends now, again whenever they change and every 30 s (its keep-alive
   interval), until the game closes it. npln_stream_poll is called by online.c a few times a second */
/* ============================================================ Gamesync documents
   one store on the host for the room being played: documents by name ("docs/__us/01"), each a MapValue of fields.
   the "__us/<user session>" documents are the server's own (one per player: uid, ussid, ucsid, st, att, ltc, tn, the
   fields bex reads back); the players write the rest. a new room clears the store */
typedef struct GDoc { char name[160]; u8* f; size_t fn; i64 ct, ut; u32 cn, un; struct GDoc* next; } GDoc;   /* times: seconds + nanos */
static GDoc* g_gd; static PMutex g_gslk; static int g_gslk_init; static int g_gs_room;
/* global values of the room (FieldTransform load/store/clear_global_value): the game keeps counters in them, e.g.
   __upcsidn, from which each player takes its upcsid (load, max 20000, +1, store) */
static struct { char name[48]; i64 v; } g_gv[32]; static int g_ngv;
static i64* gv_ref(const char* nm, int make){ for(int i=0;i<g_ngv;i++) if(!strcmp(g_gv[i].name,nm)) return &g_gv[i].v;
  if(!make || g_ngv>=32) return NULL; snprintf(g_gv[g_ngv].name,sizeof g_gv[0].name,"%s",nm); g_gv[g_ngv].v=0; return &g_gv[g_ngv++].v; }
static void gslk(void){ if(!g_gslk_init){ pm_init(&g_gslk); g_gslk_init=1; } pm_lock(&g_gslk); }
static GDoc* gd_find(const char* nm){ for(GDoc* d=g_gd;d;d=d->next) if(!strcmp(d->name,nm)) return d; return NULL; }
/* Value {integer 3 | string 7 | map 10} and KeyValue {key 1, value 2} */
static void kv_int(PB* m, const char* k, i64 v){ PB val={0}; pb_key(&val,3,0); pb_varint(&val,(u64)v); PB kv={0}; pb_str(&kv,1,k); pb_msg(&kv,2,&val); pb_msg(m,1,&kv); }
static void kv_str(PB* m, const char* k, const char* v){ PB val={0}; pb_bytes(&val,7,v,strlen(v)); PB kv={0}; pb_str(&kv,1,k); pb_msg(&kv,2,&val); pb_msg(m,1,&kv); }
static void kv_map(PB* m, const char* k){ PB val={0}; pb_bytes(&val,10,"",0); PB kv={0}; pb_str(&kv,1,k); pb_msg(&kv,2,&val); pb_msg(m,1,&kv); }
static void kv_bool(PB* m, const char* k, int v){ PB val={0}; pb_key(&val,2,0); pb_varint(&val,v? 1 : 0); PB kv={0}; pb_str(&kv,1,k); pb_msg(&kv,2,&val); pb_msg(m,1,&kv); }
static void kv_arr(PB* m, const char* k){ PB val={0}; pb_bytes(&val,9,"",0); PB kv={0}; pb_str(&kv,1,k); pb_msg(&kv,2,&val); pb_msg(m,1,&kv); }
static void kv_mapraw(PB* m, const char* k, const u8* map, size_t n){ PB val={0}; pb_bytes(&val,10,map? map : (const u8*)"",n); PB kv={0}; pb_str(&kv,1,k); pb_msg(&kv,2,&val); pb_msg(m,1,&kv); }
/* Document {name 1, fields 2, create_time 3, update_time 4} */
static void pb_time(PB* b, u32 field, i64 s, u32 ns){ PB t={0}; pb_int(&t,1,(u64)s); pb_int(&t,2,ns); pb_msg(b,field,&t); }   /* Timestamp {seconds 1, nanos 2} */ static void gd_msg(PB* out, const GDoc* d){ pb_str(out,1,d->name); pb_bytes(out,2,d->f? d->f : (const u8*)"",d->fn); pb_time(out,3,d->ct,d->cn); pb_time(out,4,d->ut,d->un); }
static void gs_notify(const GDoc* d, const char* name, int type);
/* The document store is locked throughout a write. Publish its final values together
   so peers never register a station halfway through assigning its connection ID. */
typedef struct ChangedDoc { char name[160]; struct ChangedDoc* next; } ChangedDoc;
static ChangedDoc* g_changed;
static void gd_changed(const char* name){
  ChangedDoc** tail=&g_changed;
  while(*tail){
    if(!strcmp((*tail)->name,name)) return;
    tail=&(*tail)->next;
  }
  ChangedDoc* item=malloc(sizeof *item);
  snprintf(item->name,sizeof item->name,"%s",name);
  item->next=NULL; *tail=item;
}
static void gd_publish(void){
  while(g_changed){
    ChangedDoc* item=g_changed; g_changed=item->next;
    GDoc* doc=gd_find(item->name);
    gs_notify(doc,item->name,doc? 2 : 3);
    free(item);
  }
}
static void fields_str(const u8* f, size_t fn, char* o, size_t cap){
  size_t a=0, w=0; const u8* kv; size_t kn; o[0]=0;
  while(pb_next(f,fn,1,&a,&kv,&kn) && w+80<cap){ char key[48]; pb_getstr(kv,kn,1,key,sizeof key); const u8* v; size_t vn; u64 x=0;
    if(!pb_get(kv,kn,2,&v,&vn,NULL)){ w+=snprintf(o+w,cap-w,"%s=? ",key); continue; }
    const u8* d; size_t dn;
    if(pb_get(v,vn,3,&d,&dn,&x)) w+=snprintf(o+w,cap-w,"%s=%lld ",key,(long long)x);
    else if(pb_get(v,vn,2,&d,&dn,&x)) w+=snprintf(o+w,cap-w,"%s=%s ",key,x? "true" : "false");
    else if(pb_get(v,vn,7,&d,&dn,NULL)) w+=snprintf(o+w,cap-w,"%s='%.*s' ",key,(int)(dn>40? 40 : dn),(const char*)d);
    else if(pb_get(v,vn,8,&d,&dn,NULL)){ w+=snprintf(o+w,cap-w,"%s=bytes[%u]:",key,(unsigned)dn); for(size_t i=0;i<dn && i<600 && w+4<cap;i++) w+=snprintf(o+w,cap-w,"%02x",d[i]); w+=snprintf(o+w,cap-w," "); }
    else if(pb_get(v,vn,9,&d,&dn,NULL)) w+=snprintf(o+w,cap-w,"%s=array[%u] ",key,(unsigned)dn);
    else if(pb_get(v,vn,10,&d,&dn,NULL)) w+=snprintf(o+w,cap-w,"%s=map[%u] ",key,(unsigned)dn);
    else if(pb_get(v,vn,6,&d,&dn,NULL)) w+=snprintf(o+w,cap-w,"%s=time ",key);
    else w+=snprintf(o+w,cap-w,"%s=other ",key); } }
static void gd_put(const char* nm, const u8* f, size_t fn){   /* lock held */
  GDoc* d=gd_find(nm); i64 now=(i64)time(NULL); int isnew=!d; static u32 seq; u32 ns=(u32)((plat_ns()%1000000000ull)/1000)*1000+(++seq%1000);
  if(!d){ d=calloc(1,sizeof *d); snprintf(d->name,sizeof d->name,"%s",nm); d->ct=now; d->cn=ns; d->next=g_gd; g_gd=d; }
  free(d->f); d->f=malloc(fn+1); memcpy(d->f,f,fn); d->fn=fn; d->ut=now; d->un=ns;
  (void)isnew; gd_changed(nm); }
static void gd_merge(const char* nm, const u8* f, size_t fn){   /* lock held: f's fields over the document's */
  GDoc* d=gd_find(nm); PB nf={0}; size_t a=0; const u8* kv; size_t kn;
  while(d && pb_next(d->f,d->fn,1,&a,&kv,&kn)){ char key[64]; pb_getstr(kv,kn,1,key,sizeof key); size_t b=0; const u8* kv2; size_t kn2; int dup=0;
    while(pb_next(f,fn,1,&b,&kv2,&kn2)){ char k2[64]; pb_getstr(kv2,kn2,1,k2,sizeof k2); if(!strcmp(k2,key)) dup=1; }
    if(!dup) pb_bytes(&nf,1,kv,kn); }
  pb_need(&nf,fn); memcpy(nf.p+nf.n,f,fn); nf.n+=fn; gd_put(nm,nf.p? nf.p : (const u8*)"",nf.n); free(nf.p); }
static void gd_del(const char* nm){
  for(GDoc** pp=&g_gd;*pp;pp=&(*pp)->next) if(!strcmp((*pp)->name,nm)){ GDoc* d=*pp; *pp=d->next; gd_changed(nm); free(d->f); free(d); return; } }
static void gs_room_docs(const Session* s, int direct_join){
  int plaza_join=direct_join && ss_plaza_group(s);
  gslk();
  if(s->id!=g_gs_room){ while(g_gd){ GDoc* d=g_gd; g_gd=d->next; free(d->f); free(d); } g_ngv=0; g_gs_room=s->id; }
  for(int i=0;i<s->nu;i++){ char nm[64]; snprintf(nm,sizeof nm,"docs/__us/%02x",i);
    PB m={0}; kv_str(&m,"uid",resource_id(s->user[i])); kv_int(&m,"ussid",i+1); kv_int(&m,"ucsid",i+1); kv_int(&m,"st",2); kv_map(&m,"att"); kv_map(&m,"ltc"); kv_str(&m,"tn","");
    gd_put(nm,m.p? m.p : (const u8*)"",m.n); free(m.p); }
  /* the room's own documents, read by the game's P2P plugin: __gs/f "fixed data" (gsid, addr, p, mcn, maxu, rs:
     strings, port, config, max users, a list) and __gs/s "mutable data" (cp, ip, pw, ebf, bfmin, bfmax, prp: can
     participate, public, password, backfill on/min/max, properties). types from the game's readers */
  { extern u32 online_host_ip(void); u32 ip=online_host_ip(); char host[32]; snprintf(host,sizeof host,"%u.%u.%u.%u",ip>>24,(ip>>16)&255,(ip>>8)&255,ip&255);
    PB f={0}; kv_str(&f,"gsid",s->name); kv_str(&f,"addr",ini_value("online_relay_addr","")); kv_int(&f,"p",atoi(ini_value("online_relay_port","0")));   /* Pia relay server: none, players connect directly */ kv_str(&f,"mcn",s->config); kv_int(&f,"maxu",mm_size()); kv_arr(&f,"rs");
    gd_put("docs/__gs/f",f.p? f.p : (const u8*)"",f.n); free(f.p);
    /* A direct plaza join only adds a seat. The admitted guest checks the room's cp/ip *after* that; vacancy is
       already enforced by Query/JoinGameSession. Keep host-written state, including its later party-start flags. */
    if(!plaza_join || !gd_find("docs/__gs/s")){
      PB m={0}; kv_bool(&m,"cp",plaza_join || s->nu<mm_size()); kv_bool(&m,"ip",1); kv_str(&m,"pw","");
      kv_bool(&m,"ebf",1); kv_int(&m,"bfmin",2); kv_int(&m,"bfmax",mm_size()); kv_mapraw(&m,"prp",s->props,s->propn);
      gd_put("docs/__gs/s",m.p? m.p : (const u8*)"",m.n); free(m.p); } }
  gd_publish(); pm_unlock(&g_gslk);
  LOG("online: gamesync room %s: %d user session document(s)\n",s->name,s->nu); }

/* kind 0: Track*Ticket. kind 1: Gamesync KeepUserSession, a bidirectional stream: requests come in through
   npln_bidi_msg, the answers wait in the outbox until npln_stream_poll hands them over */
typedef struct Outmsg { u8* p; size_t n; struct Outmsg* next; } Outmsg;
typedef struct GTarget { char id[160]; int coll; char docs[8][160]; int nd; } GTarget;   /* coll: docs[0] is a collection */
typedef struct Track { int kind; char name[96]; int sent; Outmsg* out; Outmsg** tail; int ended; u64 caller; i64 last;
  GTarget tg[16]; int ntg; struct Track* next; } Track;
static Track* g_watch;   /* every open KeepUserSession (g_gslk) */
void* npln_stream_open(const char* path, const u8* req, size_t n){
  if(strstr(path,"/SubscribeFriendUsers")){ Track* k=calloc(1,sizeof *k); k->kind=2; k->caller=t_caller; k->sent=-1;
    LOG("online: friends: %016llx follows its friend list\n",(unsigned long long)t_caller); return k; }
  if(!strstr(path,"/TrackGameSessionCreationTicket") && !strstr(path,"/TrackMatchmakingTicket")) return NULL;
  Track* k=calloc(1,sizeof *k); pb_getstr(req,n,1,k->name,sizeof k->name); k->sent=-1;
  LOG("online: tracking %s\n",k->name); return k; }
static void out_push(Track* k, PB* m){ Outmsg* o=calloc(1,sizeof *o); o->p=m->p; o->n=m->n; m->p=NULL; m->n=m->cap=0;
  if(!k->tail) k->tail=&k->out; *k->tail=o; k->tail=&o->next; }
static void hexlog(const char* what, const u8* q, size_t n){
  char hx[3*160+1]={0}; size_t sh= n>160? 160 : n; for(size_t i=0;i<sh;i++) sprintf(hx+i*3,"%02x ",q[i]);
  LOG("online: %s (%u bytes): %s\n",what,(unsigned)n,hx); }
void* npln_bidi_open(const char* path){
  if(!strstr(path,"/KeepUserSession")) return NULL;
  Track* k=calloc(1,sizeof *k); k->kind=1; k->tail=&k->out; snprintf(k->name,sizeof k->name,"%s",*t_gs? t_gs : "?");
  gslk(); k->next=g_watch; g_watch=k; pm_unlock(&g_gslk); return k; }
/* a document matches a target: named in it, or a direct child of its collection */
/* the target_id the responses carry: the last part of the target name ("userSessions/current/targets/1" -> "1") */
static const char* tg_id(const char* full){ const char* p=strrchr(full,'/'); return p? p+1 : full; }
static int tg_match(const GTarget* t, const char* nm){
  if(t->coll){ size_t l=strlen(t->docs[0]); return !strncmp(nm,t->docs[0],l) && nm[l]=='/' && !strchr(nm+l+1,'/'); }
  for(int i=0;i<t->nd;i++) if(!strcmp(t->docs[i],nm)) return 1; return 0; }
/* DocumentChange {target_id 1, type 2 (1 exist, 2 updated, 3 deleted), document 3} in a KeepUserSessionResponse */
static void push_change(Track* k, const char* tid, int type, const GDoc* d, const char* name){
  PB dc={0}; pb_str(&dc,1,tid); pb_int(&dc,2,(u64)type);
  PB doc={0}; if(d) gd_msg(&doc,d); else pb_str(&doc,1,name); pb_msg(&dc,3,&doc);
  PB r={0}; pb_msg(&r,2,&dc); out_push(k,&r); }
static void gs_notify(const GDoc* d, const char* name, int type){   /* g_gslk held */
  for(Track* k=g_watch;k;k=k->next) for(int i=0;i<k->ntg;i++) if(tg_match(&k->tg[i],name)){
    push_change(k,tg_id(k->tg[i].id),type,d,name); LOG("online: gamesync %s -> %s (%s)\n",name,k->name,type==3? "deleted" : type==1? "new" : "updated"); } }
/* KeepUserSessionRequest {name 1, echo 2 | update_target 3 {target 1 {name 1, documents 2 {documents 1[]},
   collection 3 {collection 1}}} | delete_target 4 {name 1}} -> KeepUserSessionResponse {echo 1 | document_change 2 |
   target_change 3 {target_id 1, type 2 (1 updated, 2 listed, 3 deleted, 4 failed)}} */
void npln_bidi_msg(void* h, const u8* q, size_t n){
  Track* k=h; const u8* d; size_t dn; char nm[160];
  pb_getstr(q,n,1,nm,sizeof nm);
  hexlog("gamesync KeepUserSession in",q,n);
  if(pb_get(q,n,2,&d,&dn,NULL)){ PB r={0}; pb_bytes(&r,1,d,dn); gslk(); out_push(k,&r); pm_unlock(&g_gslk); return; }   /* echo */
  if(pb_get(q,n,3,&d,&dn,NULL)){ const u8* t; size_t tn; GTarget g; memset(&g,0,sizeof g);
    if(pb_get(d,dn,1,&t,&tn,NULL)){ const u8* x; size_t xn; pb_getstr(t,tn,1,g.id,sizeof g.id);
      if(pb_get(t,tn,2,&x,&xn,NULL)){ size_t o=0; const u8* e; size_t en;
        while(g.nd<8 && pb_next(x,xn,1,&o,&e,&en)){ size_t l= en<159? en : 159; memcpy(g.docs[g.nd],e,l); g.docs[g.nd][l]=0; g.nd++; } }
      else if(pb_get(t,tn,3,&x,&xn,NULL)){ g.coll=1; g.nd=1; pb_getstr(x,xn,1,g.docs[0],sizeof g.docs[0]); } }
    gslk();
    int slot=-1; for(int i=0;i<k->ntg;i++) if(!strcmp(k->tg[i].id,g.id)) slot=i;
    if(slot<0 && k->ntg<16) slot=k->ntg++;
    if(slot>=0) k->tg[slot]=g;
    { PB tu={0}; pb_str(&tu,1,tg_id(g.id)); pb_int(&tu,2,1); PB r0={0}; pb_msg(&r0,3,&tu); out_push(k,&r0); }   /* the target is registered (updated) */
    int sent=0; for(GDoc* dd=g_gd;dd;dd=dd->next) if(tg_match(&g,dd->name)){ push_change(k,tg_id(g.id),1,dd,dd->name); sent++; }
    pm_unlock(&g_gslk);
    LOG("online: gamesync %s watches %s (%s%s, %d existing)\n",k->name,g.id,g.coll? "collection " : "",g.nd? g.docs[0] : "?",sent);
    PB tc={0}; pb_str(&tc,1,tg_id(g.id)); pb_int(&tc,2,2); PB r={0}; pb_msg(&r,3,&tc); gslk(); out_push(k,&r); pm_unlock(&g_gslk); return; }   /* listed */
  if(pb_get(q,n,4,&d,&dn,NULL)){ char tid[160]; pb_getstr(d,dn,1,tid,sizeof tid);
    gslk(); for(int i=0;i<k->ntg;i++) if(!strcmp(k->tg[i].id,tid)){ k->tg[i]=k->tg[--k->ntg]; break; } pm_unlock(&g_gslk);
    PB tc={0}; pb_str(&tc,1,tid); pb_int(&tc,2,3); PB r={0}; pb_msg(&r,3,&tc); gslk(); out_push(k,&r); pm_unlock(&g_gslk); return; } }   /* deleted */
void npln_bidi_end(void* h){ ((Track*)h)->ended=1; }
/* 1 = a new message in *out (caller frees); *fin = 1 when the stream should end (after this message, if any) */
int npln_stream_poll(void* h, u8** out, size_t* outn, int* fin){
  Track* k=h; *fin=0;
  if(k->kind==1){ gslk(); if(k->out){ Outmsg* o=k->out; k->out=o->next; if(!k->out) k->tail=&k->out; *out=o->p; *outn=o->n; free(o); pm_unlock(&g_gslk); return 1; }
    pm_unlock(&g_gslk); if(k->ended) *fin=1; return 0; }
  if(k->kind==2){ i64 now=(i64)time(NULL); int r=0; mmlk();
    if(k->sent!=g_nu_gen || now-k->last>=30){ PB b={0}; friend_accounts(&b,k->caller); *out=b.p; *outn=b.n; k->sent=g_nu_gen; k->last=now; r=1; }
    pm_unlock(&g_mmlk); return r; }
  mmlk(); mm_tick(); Ticket* t=tk_find(k->name); int r=0;
  if(!t){ *fin=1; pm_unlock(&g_mmlk); return 0; }
  if(t->state!=k->sent){ PB b={0}; ticket_msg(&b,t); *out=b.p; *outn=b.n; k->sent=t->state; r=1;
    LOG("online: ticket %s -> state %d\n",t->name,t->state); }
  if(t->state!=1) *fin=1;
  pm_unlock(&g_mmlk); return r; }
void npln_stream_close(void* h){ Track* k=h;
  if(k->kind==1){ gslk(); for(Track** pp=&g_watch;*pp;pp=&(*pp)->next) if(*pp==k){ *pp=k->next; break; } pm_unlock(&g_gslk); }
  while(k->out){ Outmsg* o=k->out; k->out=o->next; free(o->p); free(o); } free(k); }

/* ============================================================ nn.npln.gamesync.v1.Gamesync
   Pia's mesh runs through it after matchmaking: a document store shared by the players of one game session */
static int gamesync(const char* m, const u8* q, size_t n, PB* out){
  if(!strcmp(m,"IssueToken") || !strcmp(m,"RefreshToken")){ char us[160]; pb_getstr(q,n,1,us,sizeof us);
    PB t={0}; pb_str(&t,1,us); char a[200]; snprintf(a,sizeof a,"ojam-gs-%s",us); pb_str(&t,2,a); pb_str(&t,3,a); pb_seconds(&t,4,28800);
    pb_msg(out,1,&t); LOG("online: gamesync token for %s\n",us); return 0; }
  if(!strcmp(m,"GetDocument")){ char nm[160]; pb_getstr(q,n,1,nm,sizeof nm);
    gslk(); GDoc* d=gd_find(nm); if(d) gd_msg(out,d); pm_unlock(&g_gslk);
    LOG("online: gamesync get %s -> %s\n",nm,d? "found" : "missing"); return d? 0 : 5; }
  if(!strcmp(m,"ReadDocuments")){ size_t o=0; const u8* e; size_t en; gslk();
    while(pb_next(q,n,1,&o,&e,&en)){ char nm[160]; size_t l= en<159? en : 159; memcpy(nm,e,l); nm[l]=0;
      GDoc* d=gd_find(nm); PB rr={0}; if(d){ PB doc={0}; gd_msg(&doc,d); pb_msg(&rr,1,&doc); } else pb_str(&rr,2,nm); pb_msg(out,1,&rr); }
    pm_unlock(&g_gslk); pb_seconds(out,2,(i64)time(NULL)); return 0; }
  if(!strcmp(m,"ListDocuments")){ char par[160]; pb_getstr(q,n,1,par,sizeof par); size_t l=strlen(par); gslk();
    for(GDoc* d=g_gd;d;d=d->next) if(!strncmp(d->name,par,l) && d->name[l]=='/' && !strchr(d->name+l+1,'/')){ PB doc={0}; gd_msg(&doc,d); pb_msg(out,1,&doc); }
    pm_unlock(&g_gslk); return 0; }
  if(!strcmp(m,"QueryCollectionIds")){ char par[160]; pb_getstr(q,n,1,par,sizeof par); size_t l=strlen(par); char seen[16][64]; int ns=0; gslk();
    for(GDoc* d=g_gd;d;d=d->next) if(!strncmp(d->name,par,l) && d->name[l]=='/'){ const char* c=d->name+l+1; const char* e=strchr(c,'/'); if(!e) continue;
      char id[64]; size_t cl=(size_t)(e-c)<63? (size_t)(e-c) : 63; memcpy(id,c,cl); id[cl]=0; int dup=0; for(int i=0;i<ns;i++) if(!strcmp(seen[i],id)) dup=1;
      if(!dup && ns<16){ snprintf(seen[ns++],64,"%s",id); pb_str(out,1,id); } }
    pm_unlock(&g_gslk); return 0; }
  if(!strcmp(m,"BeginTransaction")){ pb_bytes(out,1,"ojam",4); return 0; }
  if(!strcmp(m,"RollbackTransaction")) return 0;
  if(!strcmp(m,"WriteDocuments") || !strcmp(m,"CommitTransaction") || !strcmp(m,"LazyWriteDocuments")){
    /* WriteOperation {update_document 1 {document 1} | merge_document 2 {document 1} | transform_document 3 {name 1}
       | delete_document 4 {name 1}}; each gets a WriteResult {update 1 | transform 2 | delete 3} */
    size_t o=0; const u8* op; size_t on; int lazy=!strcmp(m,"LazyWriteDocuments"); gslk();
    while(pb_next(q,n,1,&o,&op,&on)){ const u8* r; size_t rn; const u8* doc; size_t dn; char nm[160]; PB wr={0};
      int upd= !lazy && pb_get(op,on,1,&r,&rn,NULL), mrg= pb_get(op,on,lazy? 1 : 2,&r,&rn,NULL) && !upd;
      if(upd || mrg){ if(upd) pb_get(op,on,1,&r,&rn,NULL);
        if(pb_get(r,rn,1,&doc,&dn,NULL)){ const u8* f; size_t fn; pb_getstr(doc,dn,1,nm,sizeof nm);
          if(!pb_get(doc,dn,2,&f,&fn,NULL)){ f=(const u8*)""; fn=0; }
          if(mrg) gd_merge(nm,f,fn); else gd_put(nm,f,fn);
          if(!strcmp(nm,"docs/__gs/m")) gd_merge("docs/__gs/s",f,fn);   /* the owner's change (cp, ip, prp) is what the others read in the room's state */
          { char fs[2600]; fields_str(f,fn,fs,sizeof fs); LOG("online: gamesync %s %s by %s: %s\n",mrg? "merge" : "write",nm,*t_gs? t_gs : "?",fs); } }
        PB e={0}; pb_msg(&wr,1,&e); }
      else if(pb_get(op,on,lazy? 2 : 3,&r,&rn,NULL)){ pb_getstr(r,rn,1,nm,sizeof nm);
        /* FieldTransform {field_path 1, set_server_value 2 (1 = request time) | increment 3 | maximum 4 | minimum 5} */
        GDoc* d=gd_find(nm); PB tr={0}; size_t b=0; const u8* ft; size_t ftn;
        while(pb_next(r,rn,2,&b,&ft,&ftn)){ char path[64]; pb_getstr(ft,ftn,1,path,sizeof path); { char hx[3*48+1]={0}; size_t sh= ftn>48? 48 : ftn; for(size_t i=0;i<sh;i++) sprintf(hx+i*3,"%02x ",ft[i]); LOG("online: gamesync transform %s field %s: %s\n",nm,path,hx); } const u8* xv; size_t xn; u64 sv=0; i64 nv=0; int kind=0;
          { size_t l=strlen(path); if(l>=2 && path[0]=='`' && path[l-1]=='`'){ memmove(path,path+1,l-2); path[l-2]=0; } }   /* `upcsid` -> upcsid */
          char gname[48]="";
          if(pb_get(ft,ftn,2,&xv,&xn,&sv)) kind=1;
          else if(pb_get(ft,ftn,3,&xv,&xn,NULL)) kind=3; else if(pb_get(ft,ftn,4,&xv,&xn,NULL)) kind=4; else if(pb_get(ft,ftn,5,&xv,&xn,NULL)) kind=5;
          else if(pb_get(ft,ftn,6,&xv,&xn,NULL)){ kind=6; pb_getstr(ft,ftn,6,gname,sizeof gname); }
          else if(pb_get(ft,ftn,7,&xv,&xn,NULL)){ kind=7; pb_getstr(ft,ftn,7,gname,sizeof gname); }
          else if(pb_get(ft,ftn,8,&xv,&xn,NULL)){ kind=8; pb_getstr(ft,ftn,8,gname,sizeof gname); }
          i64 old=0; if(d){ size_t a=0; const u8* kv; size_t kn; while(pb_next(d->f,d->fn,1,&a,&kv,&kn)){ char key[64]; pb_getstr(kv,kn,1,key,sizeof key);
              if(!strcmp(key,path)){ const u8* v; size_t vn; const u8* dd; size_t ddn; u64 x=0; if(pb_get(kv,kn,2,&v,&vn,NULL) && pb_get(v,vn,3,&dd,&ddn,&x)) old=(i64)x; } } }
          u64 arg=0; const u8* dd; size_t ddn; if(kind>=3 && kind<=5) pb_get(xv,xn,3,&dd,&ddn,&arg);
          if(kind==6){ i64* g=gv_ref(gname,0); old= g? *g : 0; }                       /* the field takes the global's value */
          else if(kind==7){ i64* g=gv_ref(gname,1); if(g) *g=old; }                    /* the global takes the field's value */
          else if(kind==8){ for(int i=0;i<g_ngv;i++) if(!strcmp(g_gv[i].name,gname)){ g_gv[i]=g_gv[--g_ngv]; break; } }
          PB val={0};
          if(kind==1){ pb_seconds(&val,6,(i64)time(NULL)); }
          else { nv= kind==3? old+(i64)arg : kind==4? (old>(i64)arg? old : (i64)arg) : kind==5? (old<(i64)arg? old : (i64)arg) : old; pb_key(&val,3,0); pb_varint(&val,(u64)nv); }
          if(kind>=6) LOG("online: gamesync %s %s global %s -> %lld\n",nm,kind==6? "loads" : kind==7? "stores" : "clears",gname,(long long)nv);
          PB res={0}; pb_need(&res,val.n); memcpy(res.p,val.p,val.n); res.n=val.n; pb_msg(&tr,1,&res);
          if(d){ PB kv={0}; pb_str(&kv,1,path); pb_msg(&kv,2,&val); PB nf={0}; size_t a=0; const u8* okv; size_t okn;
            while(pb_next(d->f,d->fn,1,&a,&okv,&okn)){ char key[64]; pb_getstr(okv,okn,1,key,sizeof key); if(strcmp(key,path)) pb_bytes(&nf,1,okv,okn); }
            pb_msg(&nf,1,&kv); gd_put(nm,nf.p? nf.p : (const u8*)"",nf.n); free(nf.p); d=gd_find(nm); }
          else free(val.p); }
        LOG("online: gamesync transform %s\n",nm); pb_msg(&wr,2,&tr); }
      else if(pb_get(op,on,4,&r,&rn,NULL)){ pb_getstr(r,rn,1,nm,sizeof nm); gd_del(nm); LOG("online: gamesync delete %s\n",nm); PB e={0}; pb_msg(&wr,3,&e); }
      if(!lazy) pb_msg(out,1,&wr); }
    gd_publish(); pm_unlock(&g_gslk);
    pb_seconds(out,lazy? 1 : 2,(i64)time(NULL)); return 0; }
  return -1; }

/* ============================================================ dispatch */
int npln_call(const char* path, const u8* req, size_t n, int* status, u8** out, size_t* outn){
  /* "/nn.npln.<svc>.v1.<Service>/<Method>" */
  const char* m=strrchr(path,'/'); if(!m) return -1; m++;
  PB b={0}; int r=-1;
  if(strstr(path,".auth.v1.Auth/")) r=auth(m,req,n,&b);
  else if(strstr(path,".ugcstore.v1.Ugcstore/")) r=ugcstore(m,req,n,&b);
  else if(strstr(path,".matchmaking.v1.GameSessionService/")) r=gamesession(m,req,n,&b);
  else if(strstr(path,".matchmaking.v1.Matchmaker/")) r=matchmaker(m,req,n,&b);
  else if(strstr(path,".gamesync.v1.Gamesync/")) r=gamesync(m,req,n,&b);
  else if(strstr(path,".friends.v1.Friends/")) r=friends(m,req,n,&b);
  if(r<0){ free(b.p); return -1; }
  *status=r; *out=b.p; *outn=b.n; return 0; }
