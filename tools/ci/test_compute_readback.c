/* Selection tests only; real Windows board/minigame checks are documented separately. */
#include <assert.h>
#include "compute_readback.h"

/* Exercise the production allocation routine against a tiny stateful GL driver. In particular
   glBufferData on the immutable failed object would be invalid even if the pointer is NULL. */
typedef unsigned char u8;
typedef unsigned u32, GLuint, GLbitfield;
enum { GL_COPY_WRITE_BUFFER=1, GL_MAP_READ_BIT=2, GL_MAP_PERSISTENT_BIT=4,
       GL_MAP_COHERENT_BIT=8, GL_DYNAMIC_READ=16 };
static int g_cs_pmap, fail_map, maps, mutable_storage, deletes;
static GLuint next_name, bound, immutable;
static u8 mapped[1];
static int cs_pmap_on(void){return g_cs_pmap;}
static void glGenBuffers(int n,GLuint* id){assert(n==1);*id=++next_name;}
static void glBindBuffer(unsigned target,GLuint id){assert(target==GL_COPY_WRITE_BUFFER);bound=id;}
static void p_cs_bs(unsigned target,u32 bytes,const void* data,GLbitfield fl){
  assert(target==GL_COPY_WRITE_BUFFER && bytes==4096 && !data && bound);
  assert(fl==(GL_MAP_READ_BIT|GL_MAP_PERSISTENT_BIT|GL_MAP_COHERENT_BIT));immutable=bound;
}
static void* p_cs_map(unsigned target,u32 offset,u32 bytes,GLbitfield fl){
  assert(target==GL_COPY_WRITE_BUFFER && !offset && bytes==4096 && bound==immutable);
  assert(fl==(GL_MAP_READ_BIT|GL_MAP_PERSISTENT_BIT|GL_MAP_COHERENT_BIT));++maps;
  return fail_map?NULL:mapped;
}
static void glDeleteBuffers(int n,const GLuint* id){assert(n==1 && *id==bound && bound==immutable);bound=0;++deletes;}
static void glBufferData(unsigned target,u32 bytes,const void* data,unsigned usage){
  assert(target==GL_COPY_WRITE_BUFFER && bytes==4096 && !data && usage==GL_DYNAMIC_READ);
  assert(bound && bound!=immutable);++mutable_storage;
}
#define LOG(...) ((void)0)
#include "compute_staging.inc"

static void staging_checks(void){
  GLuint buf=0;g_cs_pmap=1;
  assert(cs_alloc_staging(&buf,4096)==mapped && buf==1);
  assert(maps==1 && !deletes && !mutable_storage);
  fail_map=1;
  assert(cs_alloc_staging(&buf,4096)==NULL && buf==3); /* discard immutable name 2 */
  assert(!g_cs_pmap && maps==2 && deletes==1 && mutable_storage==1);
  assert(cs_alloc_staging(&buf,4096)==NULL && buf==4);
  assert(maps==2 && deletes==1 && mutable_storage==2); /* no repeated failing map */
}

int main(void){
  staging_checks();
  const char* nv="NVIDIA Corporation", *card="NVIDIA GeForce RTX 3060/PCIe/SSE2";
  assert(swr_compute_persistent(NULL,1,nv,card,4,6,1));
  assert(swr_compute_persistent(NULL,1,nv,"NVIDIA GeForce RTX 3060",4,4,1));
  assert(!swr_compute_persistent(NULL,0,nv,card,4,6,1)); /* Linux / Wine */
  assert(!swr_compute_persistent(NULL,1,nv,card,4,3,1));
  assert(!swr_compute_persistent(NULL,1,nv,NULL,4,6,1));
  assert(!swr_compute_persistent(NULL,1,nv,"NVIDIA GeForce RTX 30600/PCIe/SSE2",4,6,1));
  assert(!swr_compute_persistent(NULL,1,nv,"Test NVIDIA GeForce RTX 3060/PCIe/SSE2",4,6,1));
  assert(!swr_compute_persistent(NULL,1,"Fake NVIDIA Corporation",card,4,6,1));
  assert(!swr_compute_persistent(NULL,1,nv,"NVIDIA GeForce RTX 3060 Ti/PCIe/SSE2",4,6,1));
  assert(!swr_compute_persistent(NULL,1,nv,"NVIDIA GeForce RTX 3060 Laptop GPU/PCIe/SSE2",4,6,1));
  assert(!swr_compute_persistent(NULL,1,nv,"NVIDIA GeForce RTX 3080/PCIe/SSE2",4,6,1));
  assert(!swr_compute_persistent(NULL,1,nv,card,4,6,0));
  assert(!swr_compute_persistent("persistent",1,nv,card,4,6,0));
  assert(!swr_compute_persistent("call",1,nv,card,4,6,1));
  assert(!swr_compute_persistent("",1,nv,card,4,6,1));
  assert(swr_compute_persistent("persistent",0,nv,"NVIDIA GeForce RTX 3080",4,6,1));
  assert(swr_compute_persistent(NULL,0,"Microsoft Corporation","D3D12 (NVIDIA GeForce RTX 3060)",4,2,1));
  assert(swr_compute_persistent(NULL,1,"ATI Technologies Inc.","AMD Radeon",4,6,1));
  assert(!swr_compute_persistent("call",1,"ATI Technologies Inc.","AMD Radeon",4,6,1));
  return 0;
}
