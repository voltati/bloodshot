// The film-only shader is opt-in. BLOODSHOT_FILM_SHADER names the folder that holds strip.py.
#ifndef _WIN32
#include <unistd.h>
#endif
enum { FilmOn=1u<<20 };
#define FilmStages "ctdmpwa"
static _Atomic unsigned char film_refused[1<<17];
static void film_refuse(unsigned key) {
  key&=FilmOn-1;
  atomic_fetch_or(film_refused+(key>>3),(unsigned char)(1u<<(key&7)));
  fprintf(stderr,"film shader: refused for key %u, the original shader is used\n",key);
}
static char *film_read(const char *name) {
  FILE *f=fopen(name,"rb");
  if (!f) return NULL;
  fseek(f,0,SEEK_END);
  long n=ftell(f);
  rewind(f);
  char *t=n>0 ? calloc((size_t)n+1,1) : NULL;
  if (t && fread(t,1,(size_t)n,f)!=(size_t)n) { free(t); t=NULL; }
  fclose(f);
  return t;
}
// Returns the short form of this renderer's own text, or NULL. The file name holds a
// hash of the text and of strip.py, so an old file is never used for a new shader.
static char *film_text(const char *source,unsigned key) {
#ifdef _WIN32
  (void)source; (void)key;
  return NULL;
#else
  const char *dir=getenv("BLOODSHOT_FILM_SHADER");
  char script[600],in[700],out[700],part[720],cmd[3000];
  if (!dir || strlen(dir)>500 || strchr(dir,'\'')) return NULL;
  snprintf(script,sizeof script,"%s/strip.py",dir);
  char *tool=film_read(script);
  if (!tool) return NULL;
  uint64_t h=14695981039346656037u;
  for (const char *p=source;*p;p++) h=(h^(unsigned char)*p)*1099511628211u;
  for (const char *p=tool;*p;p++) h=(h^(unsigned char)*p)*1099511628211u;
  free(tool);
  snprintf(out,sizeof out,"%s/film_%u_" FilmStages "_%016llx.wgsl",dir,key,(unsigned long long)h);
  char *text=film_read(out);
  if (text) return text;
  // Each caller writes its own files and renames the finished one.
  snprintf(in,sizeof in,"%s.%d.%p.in",out,(int)getpid(),(void *)&h);
  snprintf(part,sizeof part,"%s.out",in);
  FILE *f=fopen(in,"wb");
  if (!f) return NULL;
  bool ok=fputs(source,f)>=0;
  ok=fclose(f)==0 && ok;
  snprintf(cmd,sizeof cmd,"python3 '%s' '%s' '%s' " FilmStages " >&2",script,in,part);
  ok=ok && system(cmd)==0 && rename(part,out)==0;
  remove(in);
  if (!ok) { remove(part); return NULL; }
  return film_read(out);
#endif
}
// Adds FilmOn to the pipeline key when this frame keeps every folded constant.
static unsigned film_choose(unsigned key,const World *w,bool more) {
  static _Atomic bool told;
  if (!getenv("BLOODSHOT_FILM_SHADER")) return key;
  const char *broken=key&Paged ? "the size limit of one buffer" : more ? "the rule against seed and bake passes" : film_breaks(w);
  if (broken) {
    fprintf(stderr,"film shader: frame %d breaks %s, the original shader is used\n",(int)w->c[BS_CAM_SAMPLE_TICK],broken);
    return key;
  }
  if (atomic_load(film_refused+((key&(FilmOn-1))>>3))>>(key&7)&1) return key;
  if (!atomic_exchange(&told,true)) fprintf(stderr,"film shader: on\n");
  return key|FilmOn;
}
