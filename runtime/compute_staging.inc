/* SwitchRecomp - Copyright 2026 MZ Labs
   Licensed under the GNU Affero General Public License v3.0, see LICENSE.txt and NOTICE.txt.
   Forks and derived works have to keep the credit to SwitchRecomp by MZ Labs and the startup screen. */

/* Create a fresh staging buffer. Immutable storage cannot be changed back into mutable storage
   after a map failure. Replace its name before the existing driver-call path allocates it. */
static const u8* cs_alloc_staging(GLuint* buf, u32 nc){
  const u8* map=NULL;
  glGenBuffers(1,buf); glBindBuffer(GL_COPY_WRITE_BUFFER,*buf);
  if(cs_pmap_on()){
    const GLbitfield fl=GL_MAP_READ_BIT|GL_MAP_PERSISTENT_BIT|GL_MAP_COHERENT_BIT;
    p_cs_bs(GL_COPY_WRITE_BUFFER,nc,NULL,fl);
    map=(const u8*)p_cs_map(GL_COPY_WRITE_BUFFER,0,nc,fl);
    if(!map){
      LOG("gpu: mapping the compute staging buffer failed (%x), reading back by a driver call\n",glGetError());
      g_cs_pmap=0;
      glDeleteBuffers(1,buf); glGenBuffers(1,buf); glBindBuffer(GL_COPY_WRITE_BUFFER,*buf);
    }
  }
  if(!map) glBufferData(GL_COPY_WRITE_BUFFER,nc,NULL,GL_DYNAMIC_READ);
  return map;
}
