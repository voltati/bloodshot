#include <stdlib.h>
// Depth-first nodes with escape links: a miss skips the entire subtree.
// A leaf references a count plus either IDs or triples of absolute vertex
// indices and the local triangle ID (the stable equal-t tie breaker).
#include "packet.h"
#include "../reservoir.h"
#include "../probes.h"

static _Atomic int state=-1;
// The hardware tests triangles itself, so the rows would only take memory.
void pt_no_triangle_rows(void) { state=0; }
bool pt_triangle_rows(void) {
  int on=state;
  if (on<0) { const char *v=getenv("BLOODSHOT_TRIANGLE_ROWS"); state=on=v && *v=='1'; }
  return on;
}
// The affine map that takes a triangle to the unit triangle: rows u, v and
// height, worked out in double. A flat triangle keeps zero rows and is never hit.
static void unit_rows(const float *a,const float *b,const float *c,uint32_t *out) {
  double e[3],f[3],n[3],r[3][3];
  for (int k=0;k<3;k++) { e[k]=(double)b[k]-a[k]; f[k]=(double)c[k]-a[k]; }
  for (int k=0;k<3;k++) { int i=(k+1)%3,j=(k+2)%3; n[k]=e[i]*f[j]-e[j]*f[i]; }
  double nn=n[0]*n[0]+n[1]*n[1]+n[2]*n[2];
  memset(out,0,48);
  if (!(nn>0)) return;
  for (int k=0;k<3;k++) {
    int i=(k+1)%3,j=(k+2)%3;
    r[0][k]=(f[i]*n[j]-f[j]*n[i])/nn; r[1][k]=(n[i]*e[j]-n[j]*e[i])/nn; r[2][k]=n[k]/nn;
  }
  for (int q=0;q<3;q++) {
    float row[4]={(float)r[q][0],(float)r[q][1],(float)r[q][2],(float)-(r[q][0]*a[0]+r[q][1]*a[1]+r[q][2]*a[2])};
    memcpy(out+4*q,row,16);
  }
}
typedef struct {
  const float *poses;
  Node *nodes;
  uint32_t *words;
  size_t base,offset,nn,nw;
  V eye;
} Stream;
// `rest` keeps only the draws that hardware ray queries leave out, and drops
// the subtrees where nothing remains.
static void emit(Stream *s,const Tree *tree,unsigned i,const Bank *bank,const Span *span,const World *rest) {
  size_t mark=s->nn;
  Node n=tree->nodes[i],*dst=s->nodes+s->nn++;
  *dst=n;
  if (n.count) {
    size_t head=s->nw++;
    dst->start=s->offset+head;
    uint32_t kept=0;
    bool rows=span && pt_triangle_rows();
    if (rows) s->nw+=3;
    for (size_t k=n.start;k<n.start+n.count;k++) {
      unsigned id=tree->order[k];
      if (rest && !rest->objects[id].rope) continue;
      kept++;
      if (span) {
        const uint32_t *ix=bank->indices+span->index+3*id;
        for (int j=0;j<3;j++)
          s->words[s->nw++]=span->start+ix[j];
      }
      s->words[s->nw++]=id;
    }
    s->words[head]=kept;
    if (!kept) { s->nw=head; s->nn=mark; return; }
    if (rows) for (size_t k=n.start;k<n.start+n.count;k++) {
      const uint32_t *ix=bank->indices+span->index+3*tree->order[k];
      const float *v=s->poses ? s->poses : bank->vertices+8ull*span->start;
      unit_rows(v+8ull*ix[0],v+8ull*ix[1],v+8ull*ix[2],s->words+s->nw);
      s->nw+=12;
    }
  } else {
    dst->start=UINT32_MAX;
    // Bias the stackless order towards the primary rays. Camera-
    // independent BLASes stay resident. Change neither the candidate
    // sets nor the equal-distance tie keys in either hierarchy.
    unsigned r=0;
    if (!span) {
      Box a=node_box(tree->nodes[n.start]),b=node_box(tree->nodes[n.start+1]);
      V da=vmax(rgb(0),vmax(a.min-s->eye,s->eye-a.max));
      V db=vmax(rgb(0),vmax(b.min-s->eye,s->eye-b.max));
      r=dot(db,db)<dot(da,da);
    }
    emit(s,tree,n.start+r,bank,span,rest);
    emit(s,tree,n.start+1-r,bank,span,rest);
    if (s->nn==mark+1) { s->nn=mark; return; }
  }
  dst->count=s->base+s->nn;
}
static void append(Stream *s,const Tree *tree,const Bank *bank,const Span *span,const World *rest) {
  if (tree->plain) { // nothing walks it, see pt_split
    Node n=tree->nodes[0];
    n.start=s->offset+s->nw; n.count=UINT32_MAX;
    s->nodes[s->nn++]=n;
    s->words[s->nw++]=0;
    return;
  }
  size_t first=s->nn;
  emit(s,tree,0,bank,span,rest);
  for (size_t j=first;j<s->nn;j++)
    if (s->nodes[j].count==s->base+s->nn) s->nodes[j].count=UINT32_MAX;
}
// A ray query reports a triangle by its position in the mesh, not in a leaf.
static void triples(Stream *s,const Bank *bank,const Span *span) {
  const uint32_t *ix=bank->indices+span->index;
  for (uint32_t k=0;k<span->length/3*3;k++) s->words[s->nw++]=span->start+ix[k];
}
// Each binary SAH has (nodes + 1) / 2 leaves, each with one length word.
static size_t aligned(size_t n) { return (n+3)&~(size_t)3; }
static bool roomy(const Bank *bank,size_t j) {
  const Mesh *m=bank->meshes+j;
  return m->moving || (j+1==bank->ns/4 && m->span.length/3<=512);
}
// A mesh that moves gets room for the largest tree of its triangles, so a
// new pose never shifts its neighbours. The others are packed exactly.
static void size_mesh(Layout *p,const Mesh *m,bool room) {
  size_t n=m->span.length/3;
  if (m->tree.plain) { // the triples and one empty leaf
    if (room) p->words=aligned(p->words);
    p->nodes++;
    p->words+=1+(p->triangles ? 3*n : 0);
    if (room) p->words=aligned(p->words);
    return;
  }
  size_t used=room && m->tree.used ? 2*n-1 : m->tree.used;
  if (room) p->words=aligned(p->words);
  p->nodes+=used;
  if (p->triangles) p->words+=3*n;
  // With rows a leaf has four words, then four of indices and twelve of rows per triangle.
  p->words+=pt_triangle_rows() ? 4*((used+1ull)/2)+16ull*n : (used+1ull)/2+4ull*n;
  if (room) p->words=aligned(p->words);
}
static size_t tile_bytes(const Exposure *e,unsigned rows) {
  Batch t={.origin=lo(6,e->height-rows),.rows=rows};
  return pt_tile(e,&t);
}
// Layout and descriptor order must be a function of this exposure alone,
// not of which mips happened to be decoded by previous seeks or edits.
static const Mips *bound_role(const Maps *m,unsigned j) {
  static const Mips empty={0};
  const Image *image=m->images+j/2;
  return image->active&(1u<<(j%2)) ? &image->role[j%2] : &empty;
}
static bool mat_ext_active(const BsMatExt *ext,bool visible) {
  // pt_mediums_attach clears mask on optically inactive ior==1 null-medium boxes
  // so they can stay on wgpu; guard any still-visible medium_id defensively.
  return ext && (ext->present_bits || ext->matte_group || ext->weather_flags ||
                 (visible && ext->medium_id) ||
                 ext->triplanar_scale!=0.f || ext->dielectric_priority ||
                 ext->weave_warp || ext->weft_finish || ext->weft_anisotropy!=0.f ||
                 ext->specular_aa!=0.f || ext->sheer || ext->fiber_tt || ext->fiber_tint);
}
const char *pt_layout(const Exposure *e,bool triangles,Layout *p) {
  const World *w=e->world;
  const Bank *bank=w->bank;
  if (w->spheres) return "Scene3D SphereCloud3D is unsupported on wgpu";
  if (w->mediums) return "Scene3D Medium3D is unsupported on wgpu";
  if (w->alpha) return "Scene3D alpha_map is unsupported on wgpu";
  if (w->holdout) return "Scene3D holdout is unsupported on wgpu";
  if (w->reveal) return "Scene3D PassReveal3D is unsupported on wgpu";
  if (w->dome && w->c[BS_CAM_HDRI_SOURCE]>0.f &&
      w->c[BS_CAM_HDRI_SOURCE]!=floorf(w->c[BS_CAM_HDRI_SOURCE]))
    return "Scene3D Environment3D.linear_filter is unsupported on wgpu";
  if (e->groups) return "Scene3D light-group AOVs are unsupported on wgpu";
  if (e->matte) {
    // Under auto/unset, fall back to CPU so matte is written instead of skipped;
    // explicit BLOODSHOT_TRACE=wgpu still renders other AOVs and skips matte.
    const char *mode=getenv("BLOODSHOT_TRACE");
    if (!mode || strcmp(mode,"wgpu")) return "Scene3D matte AOV is unsupported on wgpu";
  }
  for (unsigned j=0;j<w->count;j++)
    if (mat_ext_active(w->objects[j].ext,w->objects[j].mask!=0u))
      return "Scene3D MatExt is unsupported on wgpu";
  if (e->width>65535*8) return "Scene3D width exceeds wgpu dispatch limit";
  if (w->count*sizeof(DrawPacket)>BS_STORAGE_LIMIT) return "Scene3D draws exceed a 128 MiB wgpu binding";
  *p=(Layout){.vertices=bank->packed_nv/8,.triangles=triangles};
  for (size_t j=0;j<bank->ns/4;j++)
    size_mesh(p,bank->meshes+j,roomy(bank,j));
  p->words=aligned(p->words);
  for (unsigned j=0;j<w->count;j++) {
    const Mesh *m=w->objects[j].canopy;
    if (!m) continue;
    size_mesh(p,m,false);
    p->vertices+=2ull*(m->span.count&CountMask);
  }
  p->nodes+=w->tree.used;
  p->words=aligned(p->words+w->count+(w->tree.used+1ull)/2);
  const Maps *m=w->maps;
  p->sky=2*m->used;
  for (unsigned j=0;j<2*m->used;j++) {
    const Mips *img=bound_role(m,j);
    unsigned x=img->width,y=img->height;
    for (unsigned k=0;k<img->levels;k++) {
      p->sky+=(size_t)x*y;
      x=(x+1)/2; y=(y+1)/2;
    }
  }
  p->texels=p->sky+1+(w->dome ? (size_t)w->dome->width*w->dome->height : 0);
  // When any immutable table or geometry stream would exceed a storage
  // binding, address all four as unfiltered, byte-preserving texture pages.
  size_t limit=PageWidth*(size_t)MaxPages;
  if (p->nodes>limit/2 || p->words>limit*4 || p->vertices>limit/2 ||
      p->texels>limit) return "Scene3D table exceeds 8192x16384 uint4 pages";
  size_t n=p->nodes*2,i=p->words/4,v=p->vertices*2,t=p->texels;
  if (n+i+v+t>2*limit) return "Scene3D tables exceed a 4 GiB wgpu budget";
  limit=BS_STORAGE_LIMIT/16;
  p->paged=n>limit || i>limit || v>limit || t>limit;
  // A wide strip can spend more space on halos than on the image. Find
  // an admissible number of rows before committing to a device exposure.
  p->rows=262144/e->width;
  { const char *big=getenv("BLOODSHOT_ROWS"); if (big && atoi(big)>0) p->rows=(unsigned)atoi(big); }
  if (!p->rows) p->rows=1;
  if (p->rows>e->height) p->rows=e->height;
  while (tile_bytes(e,p->rows)>BS_STORAGE_LIMIT) {
    p->rows/=2;
    if (!p->rows) return "Scene3D fields exceed a 128 MiB wgpu binding";
  }
  return NULL;
}
// Spare room, up to what one binding may hold.
static size_t with_slack(size_t size,size_t extra,bool paged) {
  size_t limit=paged ? (size_t)PageWidth*MaxPages*16 : BS_STORAGE_LIMIT;
  return size<=limit-extra ? size+extra : limit;
}
static const char *hierarchy(Compute *g,TraceBuffers *b,const World *w,const Layout *p,
                             DrawPacket *draws,Batch *batch) {
  const Bank *bank=w->bank;
  size_t meshes=bank->ns/4;
  size_t nodes=p->nodes*sizeof(Node),words=p->words*4,vertices=p->vertices*32;
  // The bank is resident except for meshes stamped after the device's version.
  // Replace all of it when the device missed a change of the bank itself, or
  // when a changed mesh has no room in its slot.
  bool replace=b->bank_version<bank->prefix || p->paged!=(b->nodes.view!=NULL) || p->triangles!=b->triangles ||
               nodes>b->nodes.capacity || words>b->indices.capacity || vertices>b->vertices.capacity;
  for (size_t j=0;j<meshes && !replace;j++) {
    const Mesh *mesh=bank->meshes+j;
    if (mesh->stamp<=b->bank_version || !mesh->tree.used) continue;
    Layout size={.triangles=p->triangles};
    size_mesh(&size,mesh,roomy(bank,j));
    replace=size.nodes>b->slots[j].nodes || size.words>b->slots[j].words;
  }
  Stream s={.eye=load3(w->c)};
  uint64_t resident=b->bank_version;
  b->bank_version=0;
  if (replace) {
    uint32_t *roots=realloc(b->roots,meshes*4);
    if (roots) b->roots=roots;
    struct Slot *slots=realloc(b->slots,meshes*sizeof *slots);
    if (slots) b->slots=slots;
    if (!roots || !slots) return "cannot allocate mesh roots";
    // The scene tree grows and shrinks with the draw list. Spare room keeps that from replacing the bank.
    nodes=with_slack(nodes,(size_t)p->nodes/16*sizeof(Node),p->paged);
    words=with_slack(words,aligned(p->words/16)*4,p->paged);
    if (!pt_reserve(g,&b->nodes,p->paged,nodes) || !pt_reserve(g,&b->indices,p->paged,words) ||
        !pt_reserve(g,&b->vertices,p->paged,vertices)) return "cannot reserve Scene3D geometry";
    Layout at={.triangles=p->triangles};
    b->triangles=p->triangles;
    for (size_t j=0;j<meshes;j++) {
      Layout end=at;
      bool room=roomy(bank,j);
      size_mesh(&end,bank->meshes+j,room);
      size_t word=room ? aligned(at.words) : at.words;
      b->slots[j]=(struct Slot){at.nodes,word,end.nodes-at.nodes,end.words-word};
      b->roots[j]=at.nodes;
      at=end;
    }
    b->node_count=at.nodes;
    b->index_count=aligned(at.words);
    pt_write(g,&b->vertices,0,bank->vertices,bank->packed_nv*4ull);
  }
  size_t most_nodes=replace ? b->node_count : 0,most_words=replace ? b->index_count : 0;
  if (!replace) for (size_t j=0;j<meshes;j++) if (bank->meshes[j].stamp>resident) {
    if (b->slots[j].nodes>most_nodes) most_nodes=b->slots[j].nodes;
    if (b->slots[j].words>most_words) most_words=b->slots[j].words;
  }
  if (p->nodes-b->node_count>most_nodes) most_nodes=p->nodes-b->node_count;
  if (p->words-b->index_count>most_words) most_words=p->words-b->index_count;
  s.nodes=calloc(most_nodes,sizeof(Node));
  s.words=calloc(aligned(most_words),4);
  if (!s.nodes || !s.words) {
    free(s.nodes);
    free(s.words);
    return "cannot pack Scene3D hierarchy";
  }
  for (size_t j=0;j<meshes;j++) {
    const Mesh *mesh=bank->meshes+j;
    if (!mesh->tree.used || (!replace && mesh->stamp<=resident)) continue;
    const struct Slot *slot=b->slots+j;
    if (replace) { s.nn=slot->node; s.nw=slot->word; }
    else { s.base=slot->node; s.offset=slot->word; s.nn=s.nw=0; }
    if (p->triangles) triples(&s,bank,&mesh->span); // first, so the tree may change its size
    append(&s,&mesh->tree,bank,&mesh->span,NULL);
    if (replace) continue;
    while (s.nw&3) s.words[s.nw++]=0;
    pt_write(g,&b->nodes,s.base*sizeof(Node),s.nodes,s.nn*sizeof(Node));
    pt_write(g,&b->indices,s.offset*4,s.words,s.nw*4);
    pt_write(g,&b->vertices,mesh->span.start*32ull,bank->vertices+8ull*mesh->span.start,
             bank_vertices(mesh->span.count)*32ull);
  }
  if (replace) {
    pt_write(g,&b->nodes,0,s.nodes,b->node_count*sizeof(Node));
    pt_write(g,&b->indices,0,s.words,b->index_count*4);
  }
  s.base=b->node_count; s.offset=b->index_count; s.nn=s.nw=0;
  size_t next=bank->packed_nv/8;
  for (unsigned j=0;j<w->count;j++) {
    const Object *o=w->objects+j;
    const Mesh *mesh=o->canopy;
    if (!mesh) { draws[j].mesh=p->triangles && !o->rope ? b->slots[o->mesh].word : b->roots[o->mesh]; continue; }
    // Instances can share a rest mesh but not a pose: move both endpoints
    // together and use absolute indices just like any other swept BLAS.
    draws[j].mesh=s.base+s.nn;
    Span span=mesh->span;
    size_t count=2ull*(span.count&CountMask);
    span.start=next;
    s.poses=mesh->posed;
    append(&s,&mesh->tree,bank,&span,NULL);
    s.poses=NULL;
    pt_write(g,&b->vertices,next*32,mesh->posed,count*32);
    next+=count;
  }
  batch->top=s.base+s.nn;
  append(&s,&w->tree,bank,NULL,p->triangles ? w : NULL);
  if (batch->top==s.base+s.nn) batch->top=UINT32_MAX;
  pt_write(g,&b->nodes,s.base*sizeof(Node),s.nodes,s.nn*sizeof(Node));
  free(s.nodes);
  while (s.nw&3) s.words[s.nw++]=0;
  pt_write(g,&b->indices,s.offset*4,s.words,s.nw*4);
  free(s.words);
  b->bank_version=bank->version;
  return NULL;
}
static const char *atlas(Compute *g,TraceBuffers *b,const World *w,const Layout *plan) {
  const Dome *sky=w->dome;
  const Maps *m=w->maps;
  if (b->maps_version==m->version && b->sky==(sky ? sky->source : 0) &&
      plan->paged==(b->atlas.view!=NULL)) return NULL;
  b->maps_version=0;
  Table *table=&b->atlas;
  if (!pt_reserve(g,table,plan->paged,plan->texels*sizeof(V4))) return "cannot reserve Scene3D atlas";
  // A single longitude-latitude image can already be hundreds of MiB;
  // consume each mip directly, retaining only a bounded transfer window.
  size_t window=1u<<20;
  if (plan->texels<window) window=plan->texels;
  V4 *buf=calloc(window,sizeof(V4));
  if (!buf) return "cannot stage Scene3D textures";
  size_t first=2*m->used;
  for (unsigned j=0;j<2*m->used;j++) {
    const Mips *p=bound_role(m,j);
    unsigned x=p->width,y=p->height;
    // The first texel can be beyond 2^24. Descriptors are raw uint4;
    // converting this offset to float rounds into a neighbouring image.
    uint32_t header[4]={x,y,first,p->levels};
    memcpy(buf+j,header,sizeof header);
    for (unsigned k=0;k<p->levels;k++) {
      first+=(size_t)x*y;
      x=(x+1)/2; y=(y+1)/2;
    }
  }
  size_t start=0,filled=2*m->used;
  for (unsigned j=0;j<=2*m->used;j++) {
    const Mips *p=j<2*m->used ? bound_role(m,j) : NULL;
    unsigned x=p ? p->width : sky ? sky->width : 0;
    unsigned y=p ? p->height : sky ? sky->height : 0;
    unsigned levels=p ? p->levels : sky!=NULL;
    for (unsigned k=0;k<levels;k++) {
      const V *in=p ? p->pixels[k] : sky->pixels;
      size_t i=0;
      while (i<x*y) {
        size_t n=window-filled;
        if (n>x*y-i) n=x*y-i;
        if (p) {
          for (size_t q=0;q<n;q++)
            buf[filled+q]=(V4){in[i+q].x,in[i+q].y,in[i+q].z,0};
        } else {
          for (size_t q=0;q<n;q++)
            buf[filled+q]=(V4){in[i+q].x,in[i+q].y,in[i+q].z,sky->cdf[i+q]};
        }
        filled+=n; i+=n;
        if (filled==window) {
          pt_write(g,table,start*sizeof(V4),buf,filled*sizeof(V4));
          start+=filled; filled=0;
        }
      }
      x=(x+1)/2; y=(y+1)/2;
    }
  }
  buf[filled++]=(V4){0,0,0,1};
  pt_write(g,table,start*sizeof(V4),buf,filled*sizeof(V4));
  free(buf);
  b->maps_version=m->version;
  b->sky=sky ? sky->source : 0;
  return NULL;
}
const char *pt_pack(Compute *gpu,TraceBuffers *b,const World *w,const Layout *plan,Batch *batch) {
  b->nodes.written=b->indices.written=b->vertices.written=b->atlas.written=0;
  const char *err=atlas(gpu,b,w,plan);
  if (err) return err;
  memcpy(batch->camera,w->c,sizeof batch->camera);
  batch->map_pitch=w->map_pitch;
  batch->pilots=w->pilots;
  batch->mists=w->mists;
  batch->contact_range=w->contact_range;
  batch->contact_loss=w->contact_loss;
  batch->fog_sun_inscatter=w->fog_sun_inscatter;
  batch->fog_anisotropy=w->fog_anisotropy;
  batch->fog_pad=0.f;
  batch->fog0=w->fog0;
  batch->fog1=w->fog1;
  batch->lights=w->light_count;
  batch->sky=plan->sky; batch->env_p=w->env_p;
  batch->sw=w->dome ? w->dome->width : 1;
  batch->sh=w->dome ? w->dome->height : 1;
  size_t bytes=w->count*sizeof(DrawPacket);
  DrawPacket *packet=malloc(bytes);
  if (!packet) return "cannot stage Scene3D draw packets";
  err=hierarchy(gpu,b,w,plan,packet,batch);
  if (err) { free(packet); return err; }
  for (unsigned j=0;j<w->count;j++) {
    const Object *o=w->objects+j;
    DrawPacket *p=packet+j;
    p->m=o->m;
    p->nx.xyz=o->dual.x; p->nx.w=o->area;
    p->ny.xyz=o->dual.y; p->ny.w=o->pmf;
    p->nz.xyz=o->dual.z; p->nz.w=o->cdf;
    p->mask=o->mask;
    uint32_t count=o->canopy ? o->canopy->span.count : w->bank->meshes[o->mesh].span.count;
    p->span=count;
    p->light=j<w->light_count || j>=w->count-w->mists ? w->lights[j] : 0;
  }
  bool ok=bs_upload(gpu,&b->objects,packet,bytes);
  free(packet);
  return ok ? NULL : "cannot upload Scene3D draws";
}

// Read-only within the path kernel. Keep the whole (ping-ponged) probe
// lattice across strips, but only the usable rows of reservoir/backdrop.
// Explicit halo means an edge pixel has the same neighbours at any tiling.
size_t pt_tile(const Exposure *e,Batch *t) {
  const World *w=e->world;
  const float *c=w->c;
  unsigned width=e->width,height=e->height;
  t->cells=c[BS_CAM_PROBE_ITERS] ? c[BS_CAM_PROBE_W]*c[BS_CAM_PROBE_H]*c[BS_CAM_PROBE_D] : 0;
  size_t words=t->cells*2ull*sizeof(Probe)/sizeof(V4);
  t->coal=words;
  words+=pt_clusters(w,t);
  t->di_base=words;
  if (c[BS_CAM_DI_CANDIDATES] && (w->light_count || w->dome)) {
    unsigned last=t->origin+t->rows+6;
    if (last>height) last=height;
    t->di_origin=t->origin>6 ? t->origin-6 : 0;
    t->di_rows=last-t->di_origin;
    t->di_fields=pt_fields(e);
    words+=(size_t)t->di_rows*width*t->di_fields*sizeof(Reservoir)/sizeof(V4);
  }
  t->backdrop=UINT32_MAX;
  if (e->backdrop) {
    t->backdrop=words;
    words+=(size_t)t->rows*width;
  }
  return (words ? words : 1)*sizeof(V4);
}
