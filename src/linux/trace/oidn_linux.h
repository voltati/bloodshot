// Open Image Denoise for the Linux tracer (local patch, Titanic film).
// BLOODSHOT_DENOISE=oidn replaces the a-trous passes, as it does on MetalRT.
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef void *(*OidnNewDevice)(int);
typedef void (*OidnCommit)(void *);
typedef void *(*OidnNewBuffer)(void *,size_t);
typedef void (*OidnWrite)(void *,size_t,size_t,const void *);
typedef void (*OidnRead)(void *,size_t,size_t,void *);
typedef void *(*OidnNewFilter)(void *,const char *);
typedef void (*OidnSetImage)(void *,const char *,void *,int,size_t,size_t,size_t,size_t,size_t);
typedef void (*OidnSetBool)(void *,const char *,bool);
typedef int (*OidnGetError)(void *,const char **);
typedef void (*OidnRelease)(void *);
static struct {
  void *dev,*color,*albedo,*normal,*out,*filter;
  OidnWrite write; OidnRead read; OidnCommit run; OidnGetError error;
  unsigned w,h; bool tried;
} oidn_state;
static pthread_mutex_t oidn_lock=PTHREAD_MUTEX_INITIALIZER;
static bool oidn_open(unsigned w,unsigned h) {
  if (oidn_state.tried && oidn_state.w==w && oidn_state.h==h) return oidn_state.filter!=NULL;
  if (oidn_state.tried && oidn_state.w!=w) return false;
  oidn_state.tried=true; oidn_state.w=w; oidn_state.h=h;
  const char *path=getenv("BLOODSHOT_OIDN_LIB");
  void *lib=dlopen(path && *path ? path : "libOpenImageDenoise.so.2",RTLD_NOW|RTLD_GLOBAL);
  if (!lib) { fprintf(stderr,"oidn: %s\n",dlerror()); return false; }
  union { void *p; OidnNewDevice newdev; OidnCommit commit; OidnNewBuffer newbuf; OidnWrite write; OidnRead read;
          OidnNewFilter newfilter; OidnSetImage image; OidnSetBool setbool; OidnGetError error; } f;
#define SYM(field,name) (f.p=dlsym(lib,name),f.field)
  oidn_state.error=SYM(error,"oidnGetDeviceError");
  OidnCommit commit=SYM(commit,"oidnCommitDevice");
  OidnNewDevice newdev=SYM(newdev,"oidnNewDevice");
  oidn_state.dev=newdev(3); // CUDA
  if (oidn_state.dev) commit(oidn_state.dev);
  const char *msg=NULL;
  if (!oidn_state.dev || oidn_state.error(oidn_state.dev,&msg)) {
    fprintf(stderr,"oidn: CUDA unavailable (%s), using CPU\n",msg ? msg : "no device");
    oidn_state.dev=newdev(1);
    commit(oidn_state.dev);
  } else fprintf(stderr,"oidn: CUDA device\n");
  size_t bytes=(size_t)w*h*12;
  OidnNewBuffer nb=SYM(newbuf,"oidnNewBuffer");
  oidn_state.color=nb(oidn_state.dev,bytes); oidn_state.albedo=nb(oidn_state.dev,bytes);
  oidn_state.normal=nb(oidn_state.dev,bytes); oidn_state.out=nb(oidn_state.dev,bytes);
  oidn_state.write=SYM(write,"oidnWriteBuffer"); oidn_state.read=SYM(read,"oidnReadBuffer");
  OidnSetImage image=SYM(image,"oidnSetFilterImage");
  OidnSetBool setbool=SYM(setbool,"oidnSetFilterBool");
  oidn_state.filter=SYM(newfilter,"oidnNewFilter")(oidn_state.dev,"RT");
  image(oidn_state.filter,"color",oidn_state.color,3,w,h,0,0,0);
  image(oidn_state.filter,"albedo",oidn_state.albedo,3,w,h,0,0,0);
  image(oidn_state.filter,"normal",oidn_state.normal,3,w,h,0,0,0);
  image(oidn_state.filter,"output",oidn_state.out,3,w,h,0,0,0);
  setbool(oidn_state.filter,"hdr",true);
  SYM(commit,"oidnCommitFilter")(oidn_state.filter);
  oidn_state.run=SYM(commit,"oidnExecuteFilter");
#undef SYM
  return oidn_state.filter!=NULL;
}
static bool oidn_filter(const Exposure *e) {
  const char *mode=getenv("BLOODSHOT_DENOISE");
  if (!mode || strcmp(mode,"oidn") || !e->guide) return false;
  size_t n=(size_t)e->width*e->height;
  pthread_mutex_lock(&oidn_lock);
  bool ok=oidn_open(e->width,e->height);
  float *buf=ok ? malloc(n*12) : NULL;
  if (buf) {
    bool split=e->has_glossy && e->glossy!=NULL;
    for (size_t j=0;j<n;j++) {
      V c=split ? e->output[j].xyz+e->glossy[j].xyz : e->output[j].xyz;
      buf[3*j]=c.x; buf[3*j+1]=c.y; buf[3*j+2]=c.z;
    }
    oidn_state.write(oidn_state.color,0,n*12,buf);
    for (size_t j=0;j<n;j++) {
      V c=e->guide[j].tint; bool gap=e->guide[j].id==UINT32_MAX;
      buf[3*j]=gap ? 0 : lo(1.f,hi(0.f,c.x)); buf[3*j+1]=gap ? 0 : lo(1.f,hi(0.f,c.y)); buf[3*j+2]=gap ? 0 : lo(1.f,hi(0.f,c.z));
    }
    oidn_state.write(oidn_state.albedo,0,n*12,buf);
    for (size_t j=0;j<n;j++) {
      V c=e->guide[j].normal; bool gap=e->guide[j].id==UINT32_MAX;
      buf[3*j]=gap ? 0 : c.x; buf[3*j+1]=gap ? 0 : c.y; buf[3*j+2]=gap ? 0 : c.z;
    }
    oidn_state.write(oidn_state.normal,0,n*12,buf);
    oidn_state.run(oidn_state.filter);
    const char *msg=NULL;
    if (oidn_state.error(oidn_state.dev,&msg)) { fprintf(stderr,"oidn: %s\n",msg); ok=false; }
    else {
      oidn_state.read(oidn_state.out,0,n*12,buf);
      for (size_t j=0;j<n;j++) e->output[j]=(V4){buf[3*j],buf[3*j+1],buf[3*j+2],0};
    }
    free(buf);
  } else ok=false;
  pthread_mutex_unlock(&oidn_lock);
  return ok;
}
