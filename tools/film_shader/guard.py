"""guard.py OUT.h : turns the constants that strip.py folds into a C test on the frame's own data.
A frame that fails it must use the original shader."""
import re,sys
P='eye aim sky quality limits tuning dome air dust env reuse closeEye closeAim shutter lattice probes history bank box extent'.split()
R='x y z offset base emit medium finish optic detail maps pbr coat film closeX closeY closeZ closeOffset cone lamp media scatter fuzz surface aux_maps spec_tint'.split()
s=open(__file__.replace('guard.py','strip.py')).read()
has={'Pane':0}
cam=eval(re.search(r'cam=(\{.*?\})\n',s,re.S)[1]);F,S,L=(eval(re.search(rf'\n    {n}=(\{{.*?\}})\n',s,re.S)[1]) for n in 'FSL')
o=['// Written by guard.py from the constants in strip.py.','static const char *film_breaks(const World *w) {','  const float *c=w->c;','  if (w->stellar || w->orbit || w->pilots || w->mists || w->contact_range!=0 || w->fog_sun_inscatter!=0) return "a star, pilot light, mist or contact shadow";']
def num(v): return float(re.sub(r'\.$','.0',str(v)))
for k,v in cam.items():
    n,_,f=k[4:].partition('.')
    if n not in P: continue
    if k=='cam.closeEye.w': o.append('  if (!(c[47]>0)) return "cam.closeEye.w";'); continue
    for i,q in enumerate(f):
        x=0. if v.startswith('vec3f(0') else num(v);o.append(f'  if (c[{P.index(n)*4+"xyzw".index(q)}]!={x!r}f) return "{k}";')
o.append(f'  if (!(c[{P.index("limits")*4}]>0) || !(c[{P.index("quality")*4+1}]>=4)) return "firefly limit or bounces";')
o.append('  for (unsigned j=0;j<w->count;j++) {\n    const float *m=(const float *)&w->objects[j].m; float kind=m[%d];'%(R.index('finish')*4+3))
o.append('    if (kind==-11.f) continue; // fog, handled by the uniform block')
o.append('    if (kind!=0.f && kind!=8.f) return "another kind of object";')
off=lambda k:R.index(k[:-2])*4+'xyzw'.index(k[-1])
def rows(d,pre):
    for k,v in d.items():
        if k!='finish.w': o.append(f'    if ({pre}m[{off(k)}]!={float(v)!r}f) return "{k}";')
o.append('    if ((uint32_t)m[15]&510u) return "a shadow group";');rows(F,'');rows(S,'kind==0.f && ');rows(L,'kind==8.f && ')
o+=['  }','  return NULL;','}']
open(sys.argv[1],'w').write('\n'.join(o)+'\n')
