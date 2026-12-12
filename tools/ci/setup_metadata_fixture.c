/* Synthetic metadata reader for the Easy Setup CLI test. No game files required. */
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#define TICK() Sleep(20)
#else
#include <unistd.h>
#define TICK() usleep(20000)
#endif

int main(int argc,char** argv){
  if(argc!=4 || strcmp(argv[1],"--info")) return 7;
  int base=strstr(argv[3],"fixture-base.pkg")!=NULL;
  FILE* entered=fopen(base?"base.waiting":"update.waiting","w");
  if(!entered) return 6;
  fclose(entered);
  for(int i=0;i<1000;++i){
    FILE* go=fopen(base?"base.go":"update.go","r");
    if(go){
      fclose(go);
      /* Deliberately unsupported update version: setup must reject the mock and never start building. */
      puts(base?"meta 0100965017338000 0 Application":"meta 0100965017338800 1 Patch");
      return 0;
    }
    TICK();
  }
  return 6; /* fixture limit only, nothing in real setup is timed out */
}
