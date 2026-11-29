/* GL provider check for the SDL backend (runtime/backend_sdl.c, runtime/gl_load.c): makes a Mesa EGL context
   (zink, then llvmpipe; or the drivers given as arguments), prints GL_VERSION, runs a GLSL 430 compute shader that
   writes an SSBO and checks it, then shows a coloured frame through SDL_Renderer for half a second.
   Build (macOS):
     cc -O1 -I runtime -I runtime/khronos tools/ci/test_gl_provider.c runtime/gl_load.c $(pkg-config --cflags --libs sdl3) -o test_gl_provider
   Exit 0 when one driver passed. SWR_NO_WINDOW=1 skips the window. */
#include "glfn.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>

static const char* CS =
  "#version 430\nlayout(local_size_x=64) in;\nlayout(std430,binding=0) buffer B { uint v[]; };\n"
  "void main(){ uint i=gl_GlobalInvocationID.x; v[i]=i*3u+1u; }\n";

/* a shader compile thread on a shared context, like gpu_gl.c's workers */
static void* worker(void* a){ (void)a; if(!swr_egl_worker_current(0)) return NULL;
  GLuint s=p_glCreateShader(GL_COMPUTE_SHADER); p_glShaderSource(s,1,&CS,NULL); p_glCompileShader(s); GLint ok=0; p_glGetShaderiv(s,GL_COMPILE_STATUS,&ok);
  return ok? (void*)1 : NULL; }

static int run(const char* drv){
  if(!swr_egl_create(drv,320,180,1)) return 0;
  if(!swr_gl_load(swr_egl_proc)){ printf("%s: some GL 4.3 entry points are missing\n",drv); return 0; }
  printf("%s: GL_VERSION %s | GL_RENDERER %s\n",drv,(const char*)p_glGetString(GL_VERSION),(const char*)p_glGetString(GL_RENDERER));
  GLuint s=p_glCreateShader(GL_COMPUTE_SHADER); p_glShaderSource(s,1,&CS,NULL); p_glCompileShader(s);
  GLint ok=0; p_glGetShaderiv(s,GL_COMPILE_STATUS,&ok);
  if(!ok){ char log[1024]; p_glGetShaderInfoLog(s,sizeof log,NULL,log); printf("%s: compute shader: %s\n",drv,log); return 0; }
  GLuint pr=p_glCreateProgram(); p_glAttachShader(pr,s); p_glLinkProgram(pr); p_glGetProgramiv(pr,GL_LINK_STATUS,&ok); if(!ok){ printf("%s: link failed\n",drv); return 0; }
  enum { N=256 }; GLuint b; p_glGenBuffers(1,&b); p_glBindBuffer(GL_SHADER_STORAGE_BUFFER,b); p_glBufferData(GL_SHADER_STORAGE_BUFFER,N*4,NULL,GL_DYNAMIC_COPY);
  p_glBindBufferBase(GL_SHADER_STORAGE_BUFFER,0,b); p_glUseProgram(pr); p_glDispatchCompute(N/64,1,1); p_glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
  GLuint out[N]; p_glGetBufferSubData(GL_SHADER_STORAGE_BUFFER,0,sizeof out,out);
  int bad=0; for(int i=0;i<N;i++) if(out[i]!=(GLuint)i*3u+1u) bad++;
  printf("%s: compute + SSBO: %s (%d/%d wrong)\n",drv,bad? "FAIL" : "ok",bad,N);
  pthread_t t; void* wr=NULL; pthread_create(&t,NULL,worker,NULL); pthread_join(t,&wr);
  printf("%s: shared worker context: %s\n",drv,wr? "ok" : "FAIL");
  return !bad && wr; }

int main(int argc, char** argv){
  const char* def[]={"zink","llvmpipe"}; const char** drv= argc>1? (const char**)argv+1 : def; int nd= argc>1? argc-1 : 2;
  const char* win= getenv("SWR_NO_WINDOW");
  int passed=0;
  for(int i=0;i<nd && !passed;i++) passed=run(drv[i]);
  if(!passed){ printf("no provider gave a working OpenGL 4.3\n"); return 1; }
  /* a frame through the same path the backend uses: clear framebuffer 0, read back, upload, present */
  enum { W=320, H=180 }; static unsigned px[W*H];
  p_glBindFramebuffer(GL_FRAMEBUFFER,0); p_glViewport(0,0,W,H); p_glClearColor(0.1f,0.6f,0.3f,1); p_glClear(GL_COLOR_BUFFER_BIT);
  swr_egl_readback(px,W,H); int got=swr_egl_readback(px,W,H);   /* one frame of latency */
  unsigned c=px[W*(H/2)+W/2];
  printf("readback: %s, centre pixel %08x (expect ff4d991a)\n",got? "ok" : "FAIL",c);
  if(!got || c!=0xff4d991au) return 1;
  if(win && *win=='1') return 0;
  if(!SDL_Init(SDL_INIT_VIDEO)){ printf("SDL: %s\n",SDL_GetError()); return 1; }
  SDL_Window* w; SDL_Renderer* r;
  if(!SDL_CreateWindowAndRenderer("test_gl_provider",W*2,H*2,0,&w,&r)){ printf("SDL: %s\n",SDL_GetError()); return 1; }
  printf("SDL renderer: %s\n",SDL_GetRendererName(r));
  SDL_Texture* t=SDL_CreateTexture(r,SDL_PIXELFORMAT_RGBA32,SDL_TEXTUREACCESS_STREAMING,W,H);
  SDL_UpdateTexture(t,NULL,px,W*4);
  Uint64 t0=SDL_GetTicks();
  while(SDL_GetTicks()-t0<500){ SDL_Event e; while(SDL_PollEvent(&e)){} SDL_RenderClear(r); SDL_RenderTextureRotated(r,t,NULL,NULL,0,NULL,SDL_FLIP_VERTICAL); SDL_RenderPresent(r); SDL_Delay(16); }
  SDL_Surface* shot=SDL_RenderReadPixels(r,NULL);
  if(shot){ SDL_Surface* s2=SDL_ConvertSurface(shot,SDL_PIXELFORMAT_RGBA32); unsigned v=((unsigned*)s2->pixels)[(s2->h/2)*(s2->pitch/4)+s2->w/2];
    printf("presented: centre pixel %08x\n",v); SDL_DestroySurface(s2); SDL_DestroySurface(shot); }
  SDL_Quit(); swr_egl_destroy();
  printf("PASS\n"); return 0; }
