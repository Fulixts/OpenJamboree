/* OpenJamboree online play: the host's own game plays Nintendo's NPLN servers for the players on its ZeroTier network
   (docs/ONLINE_SPEC.md). Every *.nintendo.net name points at the host (lan.c sfdnsres), port 443 on the host is
   remapped to online_port, and this server answers there: TLS (Mbed TLS, our CA's certificate from <exe>_online/),
   HTTP/2 (nghttp2) and gRPC on top. This first version logs every gRPC call and answers UNIMPLEMENTED, so the game's
   order of calls can be read from the log before the services are written. */
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#endif
#include "rt.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <unistd.h>
typedef int SOCKET;
#define INVALID_SOCKET (-1)
#define closesocket close
#endif
#include "mbedtls/ssl.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/pk.h"
#include "mbedtls/error.h"
#include "mbedtls/net_sockets.h"
#include "psa/crypto.h"
#include "mbedtls/debug.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/oid.h"
#define NGHTTP2_STATICLIB
#include "nghttp2/nghttp2.h"

extern const char* ini_value(const char*, const char*);

/* ============================================================ certificates (same on every build) */
/* Every build makes the same CA and server certificate from a public seed, so no file has to go from the host to
   the friends. shortcut: anyone with an OpenJamboree build can pose as a host on your ZeroTier network; the trust
   only exists inside the game's own online mode, never in the OS. A per-host CA would need the friends to fetch it. */
static int fixed_entropy(void* p, unsigned char* out, size_t n){ u32* c=p; for(size_t i=0;i<n;i++) out[i]=(u8)(((*c)++*2654435761u)>>24); return 0; }
static int save(const char* d, const char* name, const void* b, size_t n){
  char p[1200]; snprintf(p,sizeof p,"%s/%s",d,name); FILE* f=fopen(p,"wb"); if(!f) return 0;
  size_t w=fwrite(b,1,n,f); fclose(f); return w==n; }
static const char* const k_names[]={"t-adf89f68-lp1.lp1.t.npln.srv.nintendo.net","gamesync.npln.nintendo.net","*.npln.srv.nintendo.net",
  "*.lp1.t.npln.srv.nintendo.net","*.lp1.npln.srv.nintendo.net","*.srv.nintendo.net","*.nintendo.net","*.lp1.p.srv.nintendo.net",
  "*.p.srv.nintendo.net","*.npln.nintendo.net"};   /* every name the game connects to: .agents/docs/online-network.md */

/* writes <exe>_online/ca.der, leaf.pem, leaf.key once (stamp "gen1"; it replaces older hand-made files) */
void online_certs_ensure(void){
  char d[1100], st[1200]; snprintf(d,sizeof d,"%s%s_online",g_exedir,g_exename); snprintf(st,sizeof st,"%s/gen1",d);
  FILE* f=fopen(st,"rb"); if(f){ fclose(f); return; }
  plat_mkdir(d); psa_crypto_init();
  mbedtls_ctr_drbg_context rng; mbedtls_pk_context ca, leaf; mbedtls_x509write_cert w; u32 ctr=1;
  mbedtls_ctr_drbg_init(&rng); mbedtls_pk_init(&ca); mbedtls_pk_init(&leaf);
  static u8 der[4096], pem[8192], key[8192]; int ok=0, r, n=0;
  r=mbedtls_ctr_drbg_seed(&rng,fixed_entropy,&ctr,(const u8*)"openjamboree-ca-1",17);
  if(!r) r=mbedtls_pk_setup(&ca,mbedtls_pk_info_from_type(MBEDTLS_PK_RSA));
  if(!r) r=mbedtls_rsa_gen_key(mbedtls_pk_rsa(ca),mbedtls_ctr_drbg_random,&rng,2048,65537);
  if(!r) r=mbedtls_pk_setup(&leaf,mbedtls_pk_info_from_type(MBEDTLS_PK_RSA));
  if(!r) r=mbedtls_rsa_gen_key(mbedtls_pk_rsa(leaf),mbedtls_ctr_drbg_random,&rng,2048,65537);
  if(!r){   /* the CA */
    mbedtls_x509write_crt_init(&w); u8 sn=1;
    mbedtls_x509write_crt_set_version(&w,MBEDTLS_X509_CRT_VERSION_3); mbedtls_x509write_crt_set_md_alg(&w,MBEDTLS_MD_SHA256);
    mbedtls_x509write_crt_set_subject_key(&w,&ca); mbedtls_x509write_crt_set_issuer_key(&w,&ca);
    r=mbedtls_x509write_crt_set_subject_name(&w,"CN=OpenJamboree local CA");
    if(!r) r=mbedtls_x509write_crt_set_issuer_name(&w,"CN=OpenJamboree local CA");
    if(!r) r=mbedtls_x509write_crt_set_serial_raw(&w,&sn,1);
    if(!r) r=mbedtls_x509write_crt_set_validity(&w,"20250101000000","20450101000000");
    if(!r) r=mbedtls_x509write_crt_set_basic_constraints(&w,1,-1);
    if(!r) r=mbedtls_x509write_crt_set_key_usage(&w,MBEDTLS_X509_KU_KEY_CERT_SIGN|MBEDTLS_X509_KU_CRL_SIGN);
    if(!r) r=mbedtls_x509write_crt_set_subject_key_identifier(&w);
    if(!r){ n=mbedtls_x509write_crt_der(&w,der,sizeof der,mbedtls_ctr_drbg_random,&rng); if(n<0) r=n; }
    mbedtls_x509write_crt_free(&w); }
  if(!r){   /* the server certificate, signed by the CA */
    mbedtls_x509write_crt_init(&w); u8 sn=2;
    mbedtls_x509_san_list san[sizeof k_names/sizeof *k_names]; memset(san,0,sizeof san);
    for(size_t i=0;i<sizeof k_names/sizeof *k_names;i++){ san[i].node.type=MBEDTLS_X509_SAN_DNS_NAME;
      san[i].node.san.unstructured_name.p=(u8*)k_names[i]; san[i].node.san.unstructured_name.len=strlen(k_names[i]);
      san[i].next= i+1<sizeof k_names/sizeof *k_names? &san[i+1] : NULL; }
    mbedtls_asn1_sequence eku={{MBEDTLS_ASN1_OID,MBEDTLS_OID_SIZE(MBEDTLS_OID_SERVER_AUTH),(u8*)MBEDTLS_OID_SERVER_AUTH},NULL};
    mbedtls_x509write_crt_set_version(&w,MBEDTLS_X509_CRT_VERSION_3); mbedtls_x509write_crt_set_md_alg(&w,MBEDTLS_MD_SHA256);
    mbedtls_x509write_crt_set_subject_key(&w,&leaf); mbedtls_x509write_crt_set_issuer_key(&w,&ca);
    r=mbedtls_x509write_crt_set_subject_name(&w,"CN=t-adf89f68-lp1.lp1.t.npln.srv.nintendo.net");
    if(!r) r=mbedtls_x509write_crt_set_issuer_name(&w,"CN=OpenJamboree local CA");
    if(!r) r=mbedtls_x509write_crt_set_serial_raw(&w,&sn,1);
    if(!r) r=mbedtls_x509write_crt_set_validity(&w,"20250101000000","20450101000000");
    if(!r) r=mbedtls_x509write_crt_set_basic_constraints(&w,0,-1);
    if(!r) r=mbedtls_x509write_crt_set_key_usage(&w,MBEDTLS_X509_KU_DIGITAL_SIGNATURE|MBEDTLS_X509_KU_KEY_ENCIPHERMENT);
    if(!r) r=mbedtls_x509write_crt_set_ext_key_usage(&w,&eku);
    if(!r) r=mbedtls_x509write_crt_set_subject_alternative_name(&w,san);
    if(!r) r=mbedtls_x509write_crt_pem(&w,pem,sizeof pem,mbedtls_ctr_drbg_random,&rng);
    if(!r) r=mbedtls_pk_write_key_pem(&leaf,key,sizeof key);
    mbedtls_x509write_crt_free(&w); }
  /* x509write_crt_der writes at the end of the buffer */
  if(!r) ok= save(d,"ca.der",der+sizeof der-n,(size_t)n) && save(d,"leaf.pem",pem,strlen((char*)pem)) && save(d,"leaf.key",key,strlen((char*)key)) && save(d,"gen1","1",1);
  if(ok) LOG("online: certificates made in %s (the same on every build)\n",d);
  else { char e[160]; mbedtls_strerror(r,e,sizeof e); LOG("online: could not make the certificates in %s: %s\n",d,e); }
  mbedtls_pk_free(&ca); mbedtls_pk_free(&leaf); mbedtls_ctr_drbg_free(&rng);
}

/* ============================================================ TLS setup (once) */
static mbedtls_entropy_context g_ent; static mbedtls_ctr_drbg_context g_drbg;
static mbedtls_x509_crt g_crt; static mbedtls_pk_context g_key; static mbedtls_ssl_config g_conf;
/* one RSA key and one DRBG serve every connection thread and mbedtls is built without threading: two handshakes at
   once corrupted the key for good ("RSA - The private key operation failed" on every later handshake, bug 39) */
static PMutex g_hslk, g_rnglk;
static int locked_rng(void* p, unsigned char* out, size_t n){ pm_lock(&g_rnglk); int r=mbedtls_ctr_drbg_random(p,out,n); pm_unlock(&g_rnglk); return r; }
/* a receive timeout for the handshake (ms, 0 = none): a peer that stalls gives the handshake lock back */
static void recv_timeout(SOCKET s, int ms){
#ifdef _WIN32
  DWORD t=(DWORD)ms;
#else
  struct timeval t={ms/1000,(ms%1000)*1000};
#endif
  setsockopt(s,SOL_SOCKET,SO_RCVTIMEO,(const char*)&t,sizeof t); }
static const char* g_alpn[]={"h2",NULL};
static int g_tls_ok;
/* online_tls_debug=1..4: Mbed TLS's own trace of each handshake in the log (alerts, chosen cipher, certificate checks) */
static void tls_dbg(void* u, int lv, const char* f, int line, const char* m){ (void)u; (void)f; (void)line; LOG("tls[%d]: %s",lv,m); }

static int tls_init(void){
  char d[1100], c[1200], k[1200]; snprintf(d,sizeof d,"%s%s_online",g_exedir,g_exename);
  snprintf(c,sizeof c,"%s/leaf.pem",d); snprintf(k,sizeof k,"%s/leaf.key",d);
  pm_init(&g_hslk); pm_init(&g_rnglk);
  psa_crypto_init();
  mbedtls_entropy_init(&g_ent); mbedtls_ctr_drbg_init(&g_drbg); mbedtls_x509_crt_init(&g_crt); mbedtls_pk_init(&g_key); mbedtls_ssl_config_init(&g_conf);
  int r=mbedtls_ctr_drbg_seed(&g_drbg,mbedtls_entropy_func,&g_ent,(const u8*)"openjamboree",12);
  if(!r) r=mbedtls_x509_crt_parse_file(&g_crt,c);
  if(!r) r=mbedtls_pk_parse_keyfile(&g_key,k,NULL,mbedtls_ctr_drbg_random,&g_drbg);
  if(!r) r=mbedtls_ssl_config_defaults(&g_conf,MBEDTLS_SSL_IS_SERVER,MBEDTLS_SSL_TRANSPORT_STREAM,MBEDTLS_SSL_PRESET_DEFAULT);
  if(!r){ mbedtls_ssl_conf_rng(&g_conf,locked_rng,&g_drbg); r=mbedtls_ssl_conf_own_cert(&g_conf,&g_crt,&g_key); }
  if(!r) r=mbedtls_ssl_conf_alpn_protocols(&g_conf,g_alpn);
  { int dl=atoi(ini_value("online_tls_debug","0")); if(dl>0){ mbedtls_debug_set_threshold(dl); mbedtls_ssl_conf_dbg(&g_conf,tls_dbg,NULL); } }
  if(r){ char e[160]; mbedtls_strerror(r,e,sizeof e); LOG("online: server TLS setup failed (%s): %s\n",c,e); return 0; }
  return 1; }

/* ============================================================ one connection */
typedef struct Stream { int32_t id; char path[160], auth[2048]; u8* body; size_t n, cap; u8* resp; size_t rn, ro; int status;
  void* track; int fin, deferred, bidi; size_t used; struct Stream* next; } Stream;   /* track: a server stream (npln_stream_open); bidi: messages
                                                     come in as DATA arrives (npln_bidi_*), used = bytes of body already handed over */
typedef struct { SOCKET s; mbedtls_ssl_context ssl; nghttp2_session* h2; Stream* st; int nfr; } Conn;

static int bio_send(void* ctx, const unsigned char* b, size_t n){ int r=send(*(SOCKET*)ctx,(const char*)b,(int)n,0); return r<0? MBEDTLS_ERR_NET_SEND_FAILED : r; }
static int bio_recv(void* ctx, unsigned char* b, size_t n){ int r=recv(*(SOCKET*)ctx,(char*)b,(int)n,0); return r<0? MBEDTLS_ERR_NET_RECV_FAILED : r==0? MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY : r; }

extern void* npln_stream_open(const char* path, const u8* req, size_t n);
extern int npln_stream_poll(void* h, u8** out, size_t* outn, int* fin);
extern void npln_stream_close(void* h);
extern void* npln_bidi_open(const char* path);
extern void npln_bidi_msg(void* h, const u8* msg, size_t n);
extern void npln_bidi_end(void* h);

static Stream* stream_get(Conn* c, int32_t id, int make){
  for(Stream* s=c->st;s;s=s->next) if(s->id==id) return s;
  if(!make) return NULL;
  Stream* s=calloc(1,sizeof *s); s->id=id; s->next=c->st; c->st=s; return s; }
static void stream_drop(Conn* c, int32_t id){
  for(Stream** p=&c->st;*p;p=&(*p)->next) if((*p)->id==id){ Stream* s=*p; *p=s->next; if(s->track) npln_stream_close(s->track); free(s->body); free(s->resp); free(s); return; } }

#define NV(n,v) { (uint8_t*)(n), (uint8_t*)(v), sizeof(n)-1, strlen(v), NGHTTP2_NV_FLAG_NONE }

/* response body: the gRPC message (5-byte prefix + protobuf), then the trailers with grpc-status */
static nghttp2_ssize resp_read(nghttp2_session* h, int32_t id, uint8_t* buf, size_t len, uint32_t* fl, nghttp2_data_source* src, void* u){ (void)u;
  Stream* s=src->ptr; size_t k=s->rn-s->ro; if(k>len) k=len; memcpy(buf,s->resp+s->ro,k); s->ro+=k;
  if(s->track && s->ro>=s->rn && !s->fin){ if(k) return (nghttp2_ssize)k; s->deferred=1; return NGHTTP2_ERR_DEFERRED; }
  if(s->ro>=s->rn){ *fl|=NGHTTP2_DATA_FLAG_EOF|NGHTTP2_DATA_FLAG_NO_END_STREAM;
    char st[12]; snprintf(st,sizeof st,"%d",s->status);
    nghttp2_nv t[]={ { (uint8_t*)"grpc-status",(uint8_t*)st,11,strlen(st),NGHTTP2_NV_FLAG_NONE } };
    nghttp2_submit_trailer(h,id,t,1); }
  return (nghttp2_ssize)k; }

/* appends the server stream's new messages (5-byte gRPC prefix each) and wakes the data provider */
static void stream_tick(Conn* c, Stream* s){
  u8* m; size_t mn; int fin=0;
  while(!s->fin && npln_stream_poll(s->track,&m,&mn,&fin)){
    if(s->ro && s->ro==s->rn){ s->ro=s->rn=0; }
    s->resp=realloc(s->resp,s->rn+5+mn); u8* p=s->resp+s->rn;
    p[0]=0; p[1]=(u8)(mn>>24); p[2]=(u8)(mn>>16); p[3]=(u8)(mn>>8); p[4]=(u8)mn; if(mn) memcpy(p+5,m,mn); s->rn+=5+mn; free(m);
    if(fin) break; }
  if(fin) s->fin=1;
  if(s->deferred && (s->rn>s->ro || s->fin)){ s->deferred=0; nghttp2_session_resume_data(c->h2,s->id); } }

/* a complete request: answer it from npln.c, or UNIMPLEMENTED (logged) for methods not written yet */
extern int npln_call(const char* path, const u8* req, size_t n, int* status, u8** out, size_t* outn);
extern void npln_set_caller(const char* authorization);
static void grpc_call(Conn* c, Stream* s){
  const u8* msg= s->n>=5? s->body+5 : (const u8*)""; size_t mn= s->n>=5? s->n-5 : 0;
  int st=0; u8* out=NULL; size_t on=0;
  npln_set_caller(s->auth);
  if((s->track=npln_stream_open(s->path,msg,mn))){
    LOG("online: grpc %s (stream)\n",s->path);
    nghttp2_nv h[]={ NV(":status","200"), NV("content-type","application/grpc") };
    nghttp2_data_provider2 dp; dp.source.ptr=s; dp.read_callback=resp_read;
    stream_tick(c,s); nghttp2_submit_response2(c->h2,s->id,h,2,&dp); return; }
  if(npln_call(s->path,msg,mn,&st,&out,&on)<0){
    char hex[3*48+1]={0}; size_t show= mn>48? 48 : mn; for(size_t i=0;i<show;i++) sprintf(hex+i*3,"%02x ",msg[i]);
    LOG("online: grpc %s (%u bytes) not implemented: %s\n",s->path,(unsigned)mn,hex);
    nghttp2_nv h[]={ NV(":status","200"), NV("content-type","application/grpc"), NV("grpc-status","12"), NV("grpc-message","not implemented by the OpenJamboree host yet") };
    nghttp2_submit_response2(c->h2,s->id,h,sizeof h/sizeof h[0],NULL); return; }
  LOG("online: grpc %s -> %u bytes, status %d\n",s->path,(unsigned)on,st);
  if(st){ /* errors go out trailers-only: no message, grpc-status in the one HEADERS frame */
    char sts[12]; snprintf(sts,sizeof sts,"%d",st); free(out);
    nghttp2_nv eh[]={ NV(":status","200"), NV("content-type","application/grpc"), { (uint8_t*)"grpc-status",(uint8_t*)sts,11,strlen(sts),NGHTTP2_NV_FLAG_NONE } };
    nghttp2_submit_response2(c->h2,s->id,eh,3,NULL); return; }
  s->status=st; s->rn=5+on; s->ro=0; s->resp=malloc(s->rn);
  s->resp[0]=0; s->resp[1]=(u8)(on>>24); s->resp[2]=(u8)(on>>16); s->resp[3]=(u8)(on>>8); s->resp[4]=(u8)on; if(on) memcpy(s->resp+5,out,on); free(out);
  nghttp2_nv h[]={ NV(":status","200"), NV("content-type","application/grpc") };
  nghttp2_data_provider2 dp; dp.source.ptr=s; dp.read_callback=resp_read;
  nghttp2_submit_response2(c->h2,s->id,h,2,&dp); }

static int on_begin_headers(nghttp2_session* h, const nghttp2_frame* f, void* u){ (void)h;
  if(f->hd.type==NGHTTP2_HEADERS && f->headers.cat==NGHTTP2_HCAT_REQUEST) stream_get((Conn*)u,f->hd.stream_id,1); return 0; }
static int on_header(nghttp2_session* h, const nghttp2_frame* f, const uint8_t* n, size_t nl, const uint8_t* v, size_t vl, uint8_t fl, void* u){ (void)h; (void)fl;
  Stream* s=stream_get((Conn*)u,f->hd.stream_id,0); if(!s) return 0;
  if(nl==13 && !memcmp(n,"authorization",13)){ size_t k= vl<sizeof s->auth-1? vl : sizeof s->auth-1; memcpy(s->auth,v,k); s->auth[k]=0; }
  if(nl==5 && !memcmp(n,":path",5)){ size_t k= vl<sizeof s->path-1? vl : sizeof s->path-1; memcpy(s->path,v,k); s->path[k]=0; }
  return 0; }
static int on_data(nghttp2_session* h, uint8_t fl, int32_t id, const uint8_t* d, size_t n, void* u){ (void)h; (void)fl;
  Stream* s=stream_get((Conn*)u,id,0); if(!s) return 0;
  if(s->n+n>s->cap){ s->cap=(s->n+n)*2+256; s->body=realloc(s->body,s->cap); } memcpy(s->body+s->n,d,n); s->n+=n;
  /* a bidirectional call: hand over every complete gRPC message (5-byte prefix) right away */
  if(s->bidi && s->track){
    while(s->n-s->used>=5){ const u8* p=s->body+s->used; size_t ml=(size_t)p[1]<<24|(size_t)p[2]<<16|(size_t)p[3]<<8|p[4];
      if(s->n-s->used<5+ml) break; npln_bidi_msg(s->track,p+5,ml); s->used+=5+ml; }
    if(s->used==s->n){ s->n=s->used=0; }
    stream_tick((Conn*)u,s); }
  return 0; }
/* the request headers of a bidirectional call: answer the headers now, the messages follow both ways */
static void bidi_start(Conn* c, Stream* s){
  npln_set_caller(s->auth); s->track=npln_bidi_open(s->path); if(!s->track) return;
  s->bidi=1; LOG("online: grpc %s opened (bidirectional)\n",s->path);
  nghttp2_nv hd[]={ NV(":status","200"), NV("content-type","application/grpc") };
  nghttp2_data_provider2 dp; dp.source.ptr=s; dp.read_callback=resp_read;
  stream_tick(c,s); nghttp2_submit_response2(c->h2,s->id,hd,2,&dp); }
static int on_frame(nghttp2_session* h, const nghttp2_frame* f, void* u){ (void)h;
  /* SWR_ONLINE_FRAMES=1: every HTTP/2 frame the game sends (the first 16 of each connection) */
  { static int on=-1; if(on<0) on=getenv("SWR_ONLINE_FRAMES")!=NULL; Conn* c=u;
    if(on && c->nfr<16){ c->nfr++;
      if(f->hd.type==NGHTTP2_GOAWAY) LOG("online: frame GOAWAY error %u last stream %d\n",f->goaway.error_code,f->goaway.last_stream_id);
      else if(f->hd.type==NGHTTP2_RST_STREAM) LOG("online: frame RST_STREAM %d error %u\n",f->hd.stream_id,f->rst_stream.error_code);
      else LOG("online: frame type %u flags %x stream %d length %u\n",f->hd.type,f->hd.flags,f->hd.stream_id,(unsigned)f->hd.length); } }
  if(f->hd.type==NGHTTP2_HEADERS && !(f->hd.flags&NGHTTP2_FLAG_END_STREAM)){
    Stream* s=stream_get((Conn*)u,f->hd.stream_id,0); if(s && strstr(s->path,"gamesync") && !strstr(s->path,"KeepUserSession")) LOG("online: request %s (headers, body follows)\n",s->path);
    if(s && !s->bidi && strstr(s->path,"KeepUserSession")) bidi_start((Conn*)u,s); }
  if((f->hd.type==NGHTTP2_HEADERS || f->hd.type==NGHTTP2_DATA) && (f->hd.flags&NGHTTP2_FLAG_END_STREAM)){
    Stream* s=stream_get((Conn*)u,f->hd.stream_id,0);
    if(s && s->bidi){ if(s->track) npln_bidi_end(s->track); stream_tick((Conn*)u,s); }
    else if(s) grpc_call((Conn*)u,s); }
  return 0; }
static int on_send(nghttp2_session* h, const nghttp2_frame* f, void* u){ (void)h; (void)u;
  static int on=-1; if(on<0) on=getenv("SWR_ONLINE_FRAMES")!=NULL;
  if(on) LOG("online: sent frame type %u flags %x stream %d length %u\n",f->hd.type,f->hd.flags,f->hd.stream_id,(unsigned)f->hd.length);
  return 0; }
static int on_close(nghttp2_session* h, int32_t id, uint32_t e, void* u){ (void)h; (void)e; stream_drop((Conn*)u,id); return 0; }

static int flush_h2(Conn* c){
  for(;;){ const uint8_t* d; nghttp2_ssize n=nghttp2_session_mem_send2(c->h2,&d); if(n<0) return -1; if(n==0) return 0;
    for(nghttp2_ssize o=0;o<n;){ int w=mbedtls_ssl_write(&c->ssl,d+o,(size_t)(n-o)); if(w<0){ if(w==MBEDTLS_ERR_SSL_WANT_WRITE) continue; return -1; } o+=w; } } }

static void conn_thread(void* arg){
  Conn* c=arg; char who[64]="?";
  { struct sockaddr_in a; socklen_t l=sizeof a; if(!getpeername(c->s,(struct sockaddr*)&a,&l)) snprintf(who,sizeof who,"%s:%u",inet_ntoa(a.sin_addr),ntohs(a.sin_port)); }
  mbedtls_ssl_init(&c->ssl);
  if(mbedtls_ssl_setup(&c->ssl,&g_conf)) goto out;
  mbedtls_ssl_set_bio(&c->ssl,&c->s,bio_send,bio_recv,NULL);
  recv_timeout(c->s,10000); pm_lock(&g_hslk);   /* one handshake at a time (g_hslk) */
  int r; while((r=mbedtls_ssl_handshake(&c->ssl))!=0){ if(r!=MBEDTLS_ERR_SSL_WANT_READ && r!=MBEDTLS_ERR_SSL_WANT_WRITE){
      /* closed before any TLS: a joining game's connection test (lan.c reach_thread), or a port scan */
      if(r==MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || r==MBEDTLS_ERR_SSL_CONN_EOF){ LOG("online: %s reached the server and closed (a connection test)\n",who); pm_unlock(&g_hslk); goto out; }
      char e[160]; mbedtls_strerror(r,e,sizeof e); LOG("online: TLS handshake with %s failed: %s\n",who,e); pm_unlock(&g_hslk); goto out; } }
  pm_unlock(&g_hslk); recv_timeout(c->s,0);
  const char* alpn=mbedtls_ssl_get_alpn_protocol(&c->ssl);
  LOG("online: %s connected (%s, ALPN %s)\n",who,mbedtls_ssl_get_version(&c->ssl),alpn? alpn : "none");
  nghttp2_session_callbacks* cb; nghttp2_session_callbacks_new(&cb);
  nghttp2_session_callbacks_set_on_begin_headers_callback(cb,on_begin_headers);
  nghttp2_session_callbacks_set_on_header_callback(cb,on_header);
  nghttp2_session_callbacks_set_on_data_chunk_recv_callback(cb,on_data);
  nghttp2_session_callbacks_set_on_frame_recv_callback(cb,on_frame);
  nghttp2_session_callbacks_set_on_stream_close_callback(cb,on_close);
  nghttp2_session_callbacks_set_on_frame_send_callback(cb,on_send);
  nghttp2_session_server_new(&c->h2,cb,c); nghttp2_session_callbacks_del(cb);
  nghttp2_settings_entry se[]={{NGHTTP2_SETTINGS_MAX_CONCURRENT_STREAMS,100}};
  nghttp2_submit_settings(c->h2,NGHTTP2_FLAG_NONE,se,1);
  if(flush_h2(c)) goto done;
  u8 buf[16384]; const char* why="?"; long long rx=0; int first=1;
  for(;;){
    /* wake every 200 ms while a server stream is open, to send its news */
    int streams=0; for(Stream* s=c->st;s;s=s->next) if(s->track) streams=1;
    if(streams && !mbedtls_ssl_get_bytes_avail(&c->ssl)){
      fd_set rs; FD_ZERO(&rs); FD_SET(c->s,&rs); struct timeval tv={0,200000};
      if(select((int)c->s+1,&rs,NULL,NULL,&tv)==0){
        for(Stream* s=c->st;s;s=s->next) if(s->track) stream_tick(c,s);
        if(flush_h2(c)) break; continue; } }
    int n=mbedtls_ssl_read(&c->ssl,buf,sizeof buf);
    if(n==MBEDTLS_ERR_SSL_WANT_READ || n==MBEDTLS_ERR_SSL_WANT_WRITE) continue;
#ifdef MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET
    if(n==MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) continue;
#endif
    if(n<=0){ why= n==0 || n==MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY? "peer closed" : "read error"; break; }
    if(first){ first=0; char hx[3*24+1]={0}; for(int i=0;i<n && i<24;i++) sprintf(hx+i*3,"%02x ",buf[i]);
      if(memcmp(buf,"PRI * HTTP/2.0",14)) LOG("online: %s first bytes are not HTTP/2: %s\n",who,hx); }
    rx+=n;
    { nghttp2_ssize k=nghttp2_session_mem_recv2(c->h2,buf,(size_t)n); if(k<0){ why=nghttp2_strerror((int)k); break; } }
    if(flush_h2(c)){ why="write error"; break; }
    if(!nghttp2_session_want_read(c->h2) && !nghttp2_session_want_write(c->h2)){ why="session over (GOAWAY)"; break; } }
done:
  LOG("online: %s disconnected (%s, %lld bytes in)\n",who,why,rx);
  nghttp2_session_del(c->h2);
  while(c->st) stream_drop(c,c->st->id);
out:
  mbedtls_ssl_free(&c->ssl); closesocket(c->s); free(c); }

/* ============================================================ listener */
static void listen_thread(void* arg){ (void)arg;
  SOCKET l=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP); int one=1; setsockopt(l,SOL_SOCKET,SO_REUSEADDR,(const char*)&one,sizeof one);
  struct sockaddr_in a={0}; a.sin_family=AF_INET; a.sin_port=htons(online_port()); a.sin_addr.s_addr=INADDR_ANY;
  if(bind(l,(struct sockaddr*)&a,sizeof a) || listen(l,16)){ LOG("online: port %u is busy, this PC cannot host\n",online_port()); closesocket(l); return; }
  LOG("online: hosting on port %u (TLS + HTTP/2 + gRPC)\n",online_port());
  for(;;){
    SOCKET s=accept(l,NULL,NULL); if(s==INVALID_SOCKET) continue;
    setsockopt(s,IPPROTO_TCP,TCP_NODELAY,(const char*)&one,sizeof one);
    Conn* c=calloc(1,sizeof *c); c->s=s; plat_thread(conn_thread,c,1<<20); } }

/* ============================================================ STUN (RFC 5389), for AllocateIceServerSet
   a Binding request (type 0x0001, magic 0x2112A442, 12-byte transaction id) gets a Binding success response with the
   XOR-MAPPED-ADDRESS the request came from: how each player learns its address as the host sees it */
static void stun_thread(void* arg){ (void)arg;
  extern const char* ini_value(const char*, const char*); u16 port=(u16)atoi(ini_value("online_stun_port","3478"));
  SOCKET s=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP); struct sockaddr_in a={0}; a.sin_family=AF_INET; a.sin_port=htons(port); a.sin_addr.s_addr=INADDR_ANY;
  if(bind(s,(struct sockaddr*)&a,sizeof a)){ LOG("online: STUN port %u is busy\n",port); return; }
  LOG("online: STUN on UDP %u\n",port);
  for(;;){ u8 b[548]; struct sockaddr_in f; socklen_t fl=sizeof f; int n=recvfrom(s,(char*)b,sizeof b,0,(struct sockaddr*)&f,&fl);
    { static int said; if(said<40 && n>=20){ said++; char hx[3*40+1]={0}; int sh= n>40? 40 : n; for(int i=0;i<sh;i++) sprintf(hx+i*3,"%02x ",b[i]);
        LOG("online: STUN/TURN in from %s:%u, type %02x%02x, %d bytes: %s\n",inet_ntoa(f.sin_addr),ntohs(f.sin_port),b[0],b[1],n,hx); } }
    /* "OJFRIEND" + the asker's NSA id (online_friend_ids, below): answered with the NSA ids of everyone else online */
    if(n==16 && !memcmp(b,"OJFRIEND",8)){ extern int npln_friend_nsas(u64, u64*, int);
      u64 me; memcpy(&me,b+8,8); u64 ids[64]; int k=npln_friend_nsas(me,ids,64); u32 kk=(u32)k;
      u8 r[12+8*64]; memcpy(r,"OJFRIEND",8); memcpy(r+8,&kk,4); memcpy(r+12,ids,8*(size_t)k);
      sendto(s,(const char*)r,12+8*k,0,(struct sockaddr*)&f,fl);
      LOG("online: friends: %d friend(s) for console %016llx (%s)\n",k,(unsigned long long)me,inet_ntoa(f.sin_addr)); continue; }
    if(n<20 || b[0]!=0x00 || b[1]!=0x01 || b[4]!=0x21 || b[5]!=0x12 || b[6]!=0xA4 || b[7]!=0x42) continue;
    u16 xp=(u16)(ntohs(f.sin_port)^0x2112); u32 xi=ntohl(f.sin_addr.s_addr)^0x2112A442u;
    u8 r[32]={0x01,0x01,0x00,0x0C}; memcpy(r+4,b+4,16);                        /* success, length 12, magic + transaction id */
    u8* at=r+20; at[0]=0x00; at[1]=0x20; at[2]=0x00; at[3]=0x08; at[4]=0; at[5]=0x01;
    at[6]=(u8)(xp>>8); at[7]=(u8)xp; at[8]=(u8)(xi>>24); at[9]=(u8)(xi>>16); at[10]=(u8)(xi>>8); at[11]=(u8)xi;
    sendto(s,(const char*)r,32,0,(struct sockaddr*)&f,fl);
    static int said; if(said<6){ said++; LOG("online: STUN binding from %s:%u\n",inet_ntoa(f.sin_addr),ntohs(f.sin_port)); } } }

/* the NSA ids of the other players online on the host, for the console's friend list (nn::friends GetFriendListIds,
   svc_core.c): the plaza's group list only shows groups of NPLN friends that are also console friends. asked from
   the host's STUN port; 0 when it doesn't answer (three tries, 300 ms each) */
int online_friend_ids(u64 me, u64* out, int max){
  extern u32 online_host_ip(void); u32 ip=online_host_ip(); if(!ip) return 0;
#ifdef _WIN32
  { static int wsa; if(!wsa){ WSADATA wd; WSAStartup(MAKEWORD(2,2),&wd); wsa=1; } }
#endif
  SOCKET s=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP); if(s==INVALID_SOCKET) return 0;
  struct sockaddr_in a={0}; a.sin_family=AF_INET; a.sin_port=htons((u16)atoi(ini_value("online_stun_port","3478"))); a.sin_addr.s_addr=htonl(ip);
  u8 q[16]; memcpy(q,"OJFRIEND",8); memcpy(q+8,&me,8); int k=-1;
  for(int t=0;t<3 && k<0;t++){
    sendto(s,(const char*)q,16,0,(struct sockaddr*)&a,sizeof a);
    fd_set rs; FD_ZERO(&rs); FD_SET(s,&rs); struct timeval tv={0,300000};
    if(select((int)s+1,&rs,NULL,NULL,&tv)<=0) continue;
    u8 r[12+8*64]; int n=recv(s,(char*)r,sizeof r,0); if(n<12 || memcmp(r,"OJFRIEND",8)) continue;
    u32 c; memcpy(&c,r+8,4); if(c>(u32)(n-12)/8) c=(u32)(n-12)/8; if(c>(u32)max) c=(u32)max;
    memcpy(out,r+12,8*(size_t)c); k=(int)c; }
  closesocket(s);
  if(k<0) LOG("online: friends: the host did not answer on UDP %s\n",ini_value("online_stun_port","3478"));
  return k<0? 0 : k; }

/* ============================================================ Pia's NAT check
   (nn::pia NatPropertyDetecter, the nncs1/nncs2 servers, resolved to the host): 16-byte requests whose first
   big-endian word is the kind, 101 and 102 to nncs1, 103 to nncs2, on UDP 10025 and 10125. the answer is the kind,
   then the port and address the request came from as the host sees them; 102 is answered from the other port.
   after OpenSmash's nex_datagram (runtime/net_nex_core.c, GPL-3.0-or-later, commit 657a4d06) */
static void nat_thread(void* arg){ (void)arg;
  static const u16 ports[2]={10025,10125}; SOCKET s[2];
  for(int i=0;i<2;i++){ s[i]=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP); struct sockaddr_in a={0}; a.sin_family=AF_INET; a.sin_port=htons(ports[i]); a.sin_addr.s_addr=INADDR_ANY;
    if(bind(s[i],(struct sockaddr*)&a,sizeof a)){ LOG("online: NAT check port %u is busy\n",ports[i]); return; } }
  LOG("online: NAT check on UDP %u and %u\n",ports[0],ports[1]);
  for(;;){
    fd_set rs; FD_ZERO(&rs); FD_SET(s[0],&rs); FD_SET(s[1],&rs); SOCKET mx= s[0]>s[1]? s[0] : s[1];
    if(select((int)mx+1,&rs,NULL,NULL,NULL)<=0) continue;
    for(int i=0;i<2;i++){ if(!FD_ISSET(s[i],&rs)) continue;
      u8 b[64]; struct sockaddr_in f; socklen_t fl=sizeof f; int n=recvfrom(s[i],(char*)b,sizeof b,0,(struct sockaddr*)&f,&fl);
      if(n<16) continue;
      u32 kind=(u32)b[0]<<24|(u32)b[1]<<16|(u32)b[2]<<8|b[3]; if(kind<101 || kind>103) continue;
      u16 port=ntohs(f.sin_port); u32 ip=ntohl(f.sin_addr.s_addr);
      u8 r[16]={b[0],b[1],b[2],b[3],0,0,(u8)(port>>8),(u8)port,(u8)(ip>>24),(u8)(ip>>16),(u8)(ip>>8),(u8)ip,0,0,0,0};
      SOCKET from= kind==102? s[i^1] : s[i];
      sendto(from,(const char*)r,16,0,(struct sockaddr*)&f,fl);
      static int said; if(said<12){ said++; LOG("online: NAT check %u from %s:%u\n",kind,inet_ntoa(f.sin_addr),port); } } } }

/* started once, by the first online call, on the PC that hosts (online_host empty or one of its own addresses) */
void online_server_start(void){
  static int started; if(started || !online_is_host()) return;   /* called again when the Esc menu switches to hosting */
  started=1;
#ifdef _WIN32
  WSADATA wd; WSAStartup(MAKEWORD(2,2),&wd);
#endif
  if(!tls_init()) return;
  g_tls_ok=1;
  plat_thread(listen_thread,NULL,1<<20);
  plat_thread(nat_thread,NULL,1<<20);
  plat_thread(stun_thread,NULL,1<<20); }
