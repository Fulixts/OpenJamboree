/* SwitchRecomp - Copyright 2026 MZ Labs. AGPL-3.0; see LICENSE.txt and NOTICE.txt.
   Dedicated, single-context local seed preparation. Included after the renderer helpers
   so playback and preparation share the translator, shader key and driver cache tag. */
#include <errno.h>
#if !defined(_WIN32)
#include <unistd.h>
#endif

/* Only a binary that loads in this context is a hit, including on an interrupted prior run. */
static int seed_bin_ok(const char* path){
  FILE* f=fopen(path,"rb"); if(!f) return 0;
  u32 hdr[2]; unsigned char* bytes=NULL; int ok=0;
  if(fread(hdr,sizeof hdr,1,f)==1 && hdr[1] && hdr[1]<(64u<<20) &&
     (bytes=malloc(hdr[1])) && fread(bytes,1,hdr[1],f)==hdr[1] && fgetc(f)==EOF && !ferror(f)){
    GLuint p=glCreateProgram();
    if(p){ GLint linked=0; p_glProgramParameteri(p,GL_PROGRAM_SEPARABLE,GL_TRUE);
      p_glProgramBinary(p,hdr[0],bytes,(GLsizei)hdr[1]); glGetProgramiv(p,GL_LINK_STATUS,&linked);
      ok=linked!=0; glDeleteProgram(p); }
  }
  free(bytes); fclose(f); return ok;
}

/* Write an exclusive temporary file in the same directory. Validate its persisted bytes
   before replacing the old entry; timeout/cancellation never exposes a half-written bin. */
static int seed_publish(const char* path, u32 fmt, const void* bytes, u32 len){
  FILE* f;
#ifdef _WIN32
  char tmp[MAX_PATH];
  if(!GetTempFileNameA("shader_cache","swr",0,tmp)) return 0;
  f=fopen(tmp,"wb");
#else
  char tmp[]="shader_cache/.warm-XXXXXX";
  int fd=mkstemp(tmp); if(fd<0) return 0;
  f=fdopen(fd,"wb"); if(!f) close(fd);
#endif
  int ok=0;
  if(f){ u32 hdr[2]={fmt,len};
    ok=fwrite(hdr,sizeof hdr,1,f)==1 && fwrite(bytes,1,len,f)==len;
    if(fclose(f)) ok=0;
  }
  if(ok) ok=seed_bin_ok(tmp);
  if(ok){
#ifdef _WIN32
    ok=MoveFileExA(tmp,path,MOVEFILE_REPLACE_EXISTING)!=0;
#else
    ok=rename(tmp,path)==0;
#endif
  }
  if(!ok) remove(tmp);
  return ok;
}

static int seed_compile(Sh* sh, const char* path){
  GLuint shader=glCreateShader(shader_gl_type(sh->stage)), prog=glCreateProgram();
  GLint ok=0; void* data=NULL; int saved=0;
  if(!shader || !prog) goto done;
  const char* src=sh->src; glShaderSource(shader,1,&src,NULL); glCompileShader(shader);
  glGetShaderiv(shader,GL_COMPILE_STATUS,&ok); if(!ok) goto done;
  p_glProgramParameteri(prog,GL_PROGRAM_SEPARABLE,GL_TRUE);
  p_glProgramParameteri(prog,GL_PROGRAM_BINARY_RETRIEVABLE_HINT,GL_TRUE);
  glAttachShader(prog,shader); glLinkProgram(prog); glGetProgramiv(prog,GL_LINK_STATUS,&ok);
  if(ok){ GLint len=0; glGetProgramiv(prog,GL_PROGRAM_BINARY_LENGTH,&len);
    if(len>0 && len<(64<<20) && (data=malloc((size_t)len))){
      GLenum fmt=0; GLsizei got=0; p_glGetProgramBinary(prog,len,&got,&fmt,data);
      if(got>0 && got<=len) saved=seed_publish(path,fmt,data,(u32)got);
    }
  }
done:
  free(data); if(prog) glDeleteProgram(prog); if(shader) glDeleteShader(shader);
  return saved;
}

/* We don't launch the gameplay workers. This short-lived process is itself the compiler. */
int gpu_seed_prepare(const char** why, unsigned* compiled, unsigned* cached){
  extern int backend_compile_context(void);
  if(!backend_compile_context() || !swr_gl_load(backend_gl_proc)){ *why="no_gl_context"; return 2; }
  GLint formats=0;
  glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS,&formats);
  if(formats<=0 || !p_glProgramBinary || !p_glGetProgramBinary || !p_glProgramParameteri){
    *why="no_program_binaries"; return 2;
  }
  GLint compiler=0; glGetIntegerv(GL_SHADER_COMPILER,&compiler);
  if(!compiler){ *why="compiler_unavailable"; return 2; }
  sep_init(); if(!g_sep){ *why="no_separable_programs"; return 2; }
  FILE* f=fopen(INPUTS_PATH,"rb");
  if(!f){ *why=errno==ENOENT? "no_seed" : "seed_unreadable"; return errno==ENOENT? 2 : 3; }
  shader_caps_version();
  const char* rn=(const char*)glGetString(GL_RENDERER);
  if(!rn || !glGetString(GL_VERSION)){ fclose(f); *why="no_driver_id"; return 2; }
  typedef const GLubyte* (APIENTRY*GSI)(GLenum,GLuint);
  GSI gsi=(GSI)backend_gl_proc("glGetStringi"); GLint n=0; int vl=0;
  glGetIntegerv(GL_NUM_EXTENSIONS,&n);
  for(int i=0; gsi && i<n; ++i){ const char* e=(const char*)gsi(GL_EXTENSIONS,(GLuint)i); if(e) vl|=shader_caps_layer(e); }
  shader_caps_set_layer(vl); shader_caps_warp(rn);
  GLint vs=0,fs=0; glGetIntegerv(GL_MAX_VERTEX_UNIFORM_BLOCKS,&vs);
  glGetIntegerv(GL_MAX_FRAGMENT_UNIFORM_BLOCKS,&fs); shader_caps_ubo(vs,fs);
  /* rs_update chooses the last UBO binding; this also appears literally in GLSL. */
  extern int g_rs_binding; GLint bindings=0; glGetIntegerv(GL_MAX_UNIFORM_BUFFER_BINDINGS,&bindings);
  if(bindings>=2) g_rs_binding=bindings-1;
  pcache_init();
  /* Read incrementally: a full Jamboree seed can hold thousands of stages. */
  int rc=0; *why="seed_verified";
  for(;;){
    u32 h[12]; size_t got=fread(h,1,sizeof h,f);
    if(!got && feof(f) && !ferror(f)) break;
    if(got!=sizeof h || h[0]!=INPUTS_MAGIC || h[1]>ST_FS || h[2]>1 || h[8]>256 || h[9]<96 || h[9]>0x10000){
      rc=3; *why="invalid_seed"; break;
    }
    CbRead reads[256]; _Alignas(8) u8 code[0x10000]={0};
    if((h[8] && fread(reads,sizeof *reads,h[8],f)!=h[8]) || fread(code,1,h[9],f)!=h[9]){
      rc=3; *why="truncated_seed"; break;
    }
    InRec r={h[1],h[2],h[3],h[4],h[5],h[6],h[7],h[8],h[9],reads,code};
    Sh sh={0}; sh.src=input_glsl(&sh,&r,code);
    if(!sh.src){ rc=3; *why="translation_failed"; continue; }
    u64 key=sh_key(&sh); char path[160];
    snprintf(path,sizeof path,"shader_cache/%s_s%016llx.bin",g_pc_tag,(unsigned long long)key);
    if(seed_bin_ok(path)){ ++*cached; }
    else {
      /* Never retry a program that already took down the player's driver. */
      const char* const prefixes[]={"crash_","crashx_","crashp_"}; int blocked=0;
      for(unsigned j=0;j<3;j++){ char mark[160]; snprintf(mark,sizeof mark,"shader_cache/%s%016llx.txt",prefixes[j],(unsigned long long)key);
        FILE* hfile=fopen(mark,"rb"); if(hfile){ fclose(hfile); blocked=1; break; } }
      if(blocked){ rc=3; *why="known_driver_failure"; }
      else if(seed_compile(&sh,path)){ ++*compiled; }
      else { rc=3; *why="compile_or_write_failed"; }
    }
    free(sh.src);
  }
  if(fclose(f)){ rc=3; *why="seed_read_failed"; }
  if(!rc && !*cached && !*compiled){ rc=2; *why="empty_seed"; }
  return rc;
}
