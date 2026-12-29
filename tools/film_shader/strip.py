"""strip.py IN.wgsl OUT.wgsl STAGES : film-only variant of the renderer's own shader.
c  constants that hold in every exported frame (camera switches, material fields, one hit kind, one light kind)
p  pixel sums stay in the result buffer while a path runs, not in registers
t  BVH nodes fetched as two vec4, no variable vector index, no short-circuit logic in the triangle test (same arithmetic)
d  the shadow ray of a bounce is traced after the next direction is chosen, so the surface and lobes are dead by then
m  the texture loop visits only the five map slots this film uses
w  the box walk is its own small loop that ends at a leaf (same order, same tests)
a  shadow rays through water stop at the first opaque surface, other nearest-hit rays do not
Every replacement must match, or the script stops."""
import re,sys
src,out,stages=sys.argv[1:4];s=open(src).read()
has={m[1]:m[2]=='true' for m in re.finditer(r'const has(\w+)=(true|false);',s)}
def sub(a,b,n=1,text=None):
    global s
    c=s.count(a)
    if c<1 or (n and c!=n): sys.exit(f'{c} matches (wanted {n}) for: {a[:70]}')
    s=s.replace(a,b)
def body(fn):
    i=re.search(r'^fn '+fn+r'\(',s,re.M).start();j=s.index('\n}',i)+2;return i,j
def infn(fn,f):
    global s
    i,j=body(fn);t=f(s[i:j])
    if t==s[i:j]: sys.exit('nothing changed in '+fn)
    s=s[:i]+t+s[j:]
if 'c' in stages:
    cam={'cam.sky.xyz':'vec3f(0)','cam.sky.w':'0.','cam.shutter.x':'0.','cam.shutter.z':'0.','cam.shutter.w':'0.','cam.closeEye.w':'1.',
     'cam.dome.xyz':'vec3f(0)','cam.dome.w':'1.','cam.bank.x':'0.','cam.bank.y':'0.','cam.bank.z':'0.','cam.bank.w':'0.','cam.quality.z':'1.',
     'cam.tuning.z':'0.','cam.tuning.w':'0.','cam.limits.z':'0.','cam.reuse.z':'0.','cam.history.y':'0.','cam.diFields':'0u','cam.cells':'0u',
     'cam.stellar':'0u','cam.panes':'1u' if has['Pane'] else '0u','cam.mists':'0u','cam.contactRange':'0.','cam.fogSunInscatter':'0.','cam.pilots':'0u'}
    i=s.index('fn sq(x:f32)')
    head,t=s[:i],s[i:]
    for k,v in cam.items(): t=re.sub(re.escape(k)+r'(?![\w.])',v,t)
    t=t.replace('cam.limits.x>0.','true').replace('cam.quality.y>=4.','true')
    # Fields equal in all draws of the film, whatever their kind.
    F={'x.w':0,'y.w':0,'z.w':0,'finish.y':0,'optic.x':0,'optic.z':0,'optic.w':0,'detail.x':1,'detail.w':0,'pbr.x':0,'pbr.w':1,'coat.x':1,'coat.y':1,
     'coat.z':1,'coat.w':1.5,'film.x':0,'film.y':1.38,'film.z':0,'closeX.w':0,'closeY.w':0,'closeZ.w':0,'closeOffset.w':0,'cone.w':0,'lamp.y':0,'media.w':0,
     'scatter.x':0,'scatter.y':0,'scatter.z':0,'scatter.w':0,'fuzz.w':0,'surface.y':0,'aux_maps.x':0,'aux_maps.y':0,'aux_maps.z':0,'aux_maps.w':0}
    # Fields equal in all surfaces a ray can hit (kind 0). Lights are never hit: their mask is 0.
    S={'finish.w':0,'detail.z':0,'cone.x':0,'cone.y':0,'cone.z':0,'lamp.x':0,'lamp.w':1,'surface.x':.5,'surface.z':1,'surface.w':1,'spec_tint.w':1}
    L={'finish.w':8,'detail.z':0,'cone.x':1,'cone.y':-1,'lamp.x':1}
    f=lambda v:('%g'%v+'.') if v==int(v) else '%g'%v
    def fold(t,d):
        for k,v in d.items(): t=re.sub(r'\b(?:m|medium|o|lm)\.'+re.escape(k)+r'(?![\w.])',f(v),t)
        return t
    t=fold(t,F)
    parts=re.split(r'(?m)^(?=fn |@compute)',t)
    for q,p in enumerate(parts):
        n=re.match(r'(?:@compute.*\n)?fn (\w+)',p);n=n[1] if n else ''
        if n=='medium' : continue
        parts[q]=fold(p,L if n in ('propose','pointFlux') else S)
    s=head+''.join(parts)
    # reflectance() and finish() read whole rows
    infn('reflectance',lambda t:t.replace('let finish=objects[id].finish;','let finish=vec4f(objects[id].finish.xyz,0.);').replace('objects[id].coat.w','1.5').replace('let film=objects[id].film;','let film=vec4f(0.,1.38,0.,objects[id].film.w);'))
    infn('coatPath',lambda t:re.sub(r'let coat=.*;','return vec3f(1);',t,count=1).split('return vec3f(1);')[0]+'return vec3f(1);\n}')
    infn('internalReturn',lambda t:t.replace('objects[id].coat','vec4f(1.,1.,1.,1.5)'))
    infn('closeOffset',lambda t:t[:t.index('{')]+'{return 0u;}')
    infn('pose',lambda t:t[:t.index('if(')]+'return Pose(mat3x3f(m.x.xyz,m.y.xyz,m.z.xyz),mat3x3f(m.nx.xyz,m.ny.xyz,m.nz.xyz),m.offset.xyz);\n}')
    infn('escape',lambda t:t[:t.index('    for(var j')]+'    return sky;\n}')
    infn('escapeDirect',lambda t:t[:t.index('    for(var j')]+'    return sky;\n}')
    if not has['Pane']: s=s.replace('(u32(m.offset.w)&512u)!=0u','false')
    s=s.replace('for(var branch=0u;branch<2u;branch++) {','for(var branch=0u;branch<1u;branch++) {')
if 'p' in stages:
    # Only what the next sample needs stays live: the sample count and the third-largest value are re-read.
    infn('trace',lambda t:t.replace('var pixel:Pixel;','').replace('var gpix:Pixel;','')
      .replace('if(cam.first!=0u || cam.history.y>0.) {pixel=pixels[i];}','if(cam.first!=0u || cam.history.y>0.) {}').replace('if(cam.first!=0u || 0.>0.) {pixel=pixels[i];}','if(cam.first!=0u) {}')
      .replace('else {\n        pixel.samples=budget(p);','else {\n        pixels[i]=Pixel();if(split) {pixels[i+strip]=Pixel();}\n        pixels[i].samples=budget(p);')
      .replace(re.search(r'if\(hasStar && [^{]*\{pixel\.samples=limb.*\}',t)[0],'')
      .replace('if(split && cam.first!=0u) {gpix=pixels[i+strip];}','')
      .replace('min(cam.end,pixel.samples)','last')
      .replace('    for(var j=cam.first;','    var last=min(cam.end,pixels[i].samples);\n    for(var j=cam.first;')
      .replace('let s=path(lens(t),p,n,t,pixel.samples);','let s=path(lens(t),p,n,t,0u);\n        var pixel=pixels[i];var gpix:Pixel;if(split) {gpix=pixels[i+strip];}')
      .replace('    if(cam.end==cam.count) {','    var pixel=pixels[i];var gpix:Pixel;if(split) {gpix=pixels[i+strip];}\n    if(cam.end==cam.count) {')
      .replace('pixel.samples=j+1u;','pixel.samples=j+1u;last=j+1u;'))
    # write back at the end of each sample
    i,j=body('trace') if False else (s.index('fn trace(@builtin'),len(s))
    t=s[i:j];k=t.index('    var pixel=pixels[i];var gpix:Pixel;if(split) {gpix=pixels[i+strip];}\n    if(cam.end==cam.count)')
    e=t.rindex('    }\n',0,k);t=t[:e]+'        pixels[i]=pixel;if(split) {pixels[i+strip]=gpix;}\n'+t[e:];s=s[:i]+t+s[j:]
if 't' in stages:
    sub('var<storage,read> nodes:array<Node>;','var<storage,read> nodes:array<NodeQ>;\nstruct NodeQ { a:vec4u, b:vec4u, }')
    sub('fn nodeAt(i:u32)->Node {return nodes[i];}','fn nodeAt(i:u32)->Node {let q=nodes[i];return Node(bitcast<vec3f>(q.a.xyz),q.a.w,bitcast<vec3f>(q.b.xyz),q.b.w);}')
    i,j=body('wtEdge')
    s=s[:i]+'''fn axis3(v:vec3f,k:u32)->f32 {return select(select(v.z,v.y,k==1u),v.x,k==0u);}
fn wtEdge(p:vec2f,q:vec2f)->f32 {
    let flip=(p.x>q.x) | ((p.x==q.x) & (p.y>q.y));
    let a=select(p,q,flip);let b=select(q,p,flip);
    let e=a.x*b.y-a.y*b.x;
    return select(select(e,-e,flip),0.,(p.x==q.x) & (p.y==q.y));
}'''+s[j:]
    infn('traverse',lambda t:re.sub(r'\b(d|va|vb|vc)\[(k[xyz])\]',r'axis3(\1,\2)',t)
      .replace('if((u0<0. || u1<0. || u2<0.) && (u0>0. || u1>0. || u2>0.)) {continue;}','if(((u0<0.) | (u1<0.) | (u2<0.)) & ((u0>0.) | (u1>0.) | (u2>0.))) {continue;}'))
if 'w' in stages:
    walk='''var leaf%(v)s=none;
%(p)sloop {
%(p)s    let q=nodeAt(%(v)s);
%(p)s    let into=overlaps(q,%(o)s,%(i)s,h.t);
%(p)s    if(into & (q.list!=none)) {leaf%(v)s=q.list;%(v)s=q.escape;break;}
%(p)s    %(v)s=select(q.escape,%(v)s+1u,into);
%(p)s    if(%(v)s==none) {break;}
%(p)s}
%(p)sif(leaf%(v)s==none) {break;}'''
    def f(t):
        for a,v,d in (('''let a=nodeAt(i);
        if(!overlaps(a,r.o,inv,h.t)) {i=a.escape; continue;}
        if(a.list==none) {i++;continue;}
        i=a.escape;''','i',dict(v='i',o='r.o',i='inv',p=' '*8)),('''let b=nodeAt(k);
                if(!overlaps(b,o,invD,h.t)) {k=b.escape;continue;}
                if(b.list==none) {k++;continue;}
                k=b.escape;''','k',dict(v='k',o='o',i='invD',p=' '*16))):
            if t.count(a)!=1: sys.exit('no walk '+v)
            t=t.replace(a,walk%d)
        return t.replace('a.list','leafi').replace('b.list','leafk')
    infn('traverse',f)
if 'm' in stages:
    i=s.index('let refs=array<f32,11>(');j=s.index(';',i)
    s=s[:i]+'let refs=array<f32,5>(m.maps.x,m.maps.y,m.maps.z,m.pbr.y,m.pbr.z)'+s[j:]
    sub('for(var j=0u;j<11u;j++) {\n            if(refs[j]==0.) {continue;}','for(var q5=0u;q5<5u;q5++) {\n            let ref5=refs[q5];if(ref5==0.) {continue;}\n            let j=q5+u32(q5>2u);')
    sub('textureMap(refs[j],','textureMap(ref5,')
if 'd' in stages:
    if 'c' not in stages or any(has[k] for k in ('Fire','Fiber','Star','DI','Grid','Air')): sys.exit('d needs c and none of fire, fiber, star, DI, grid, air')
    i,j=body('path');t=s[i:j]
    def r(a,b,n=1):
        global t
        if t.count(a)!=n: sys.exit(f'{t.count(a)} matches in path for '+a[:60])
        t=t.replace(a,b)
    k=t.index('        let terminal=depth==maxDepth;');e=t.rindex('    }\n    }\n    if(split)')
    head,t,tail=t[:k],t[k:e],t[e:]
    t=t.replace('continue;','go=true;break;')
    r('if(hasDirect) {sun=direct(s,l,n,key,time,last,p,hit.t);}','''if(hasDirect) {
            let pick=candidate(s,l,vec3f(draw(n,key+5u),draw(n,key+6u),draw(n,key+7u)),last);
            if(peak(pick.flux)>0.) {pend=true;pr=Ray(pick.p,pick.d);pd=pick.distance;pf=pick.flux;pg=pick.diff;pw=weight*(1.-water);pp=primarySplit;}
        }''')
    r('sample.light+=weight*(1.-water)*(sun.total+cached);','')
    r('if(primarySplit) {sample.diff+=weight*(1.-water)*(sun.diff+cached);}','')
    r('sumAfter0=sample.light;','keep=true;')
    head=head.replace('    for(var branch=0u;','''    var pend=false;var pr:Ray;var pd=0.;var pf=vec3f(0);var pg=vec3f(0);var pw=vec3f(0);var pp=false;var keep=false;
    for(var branch=0u;''')
    t='        var go=false;\n        switch 0u { default: {\n'+t+'''        go=true;
        } }
        if(pend) {
            pend=false;
            let vis=visibilitySkipped(pr,pd,time,0.,0u).xyz;
            if(peak(vis)>0.) {
                sample.light+=pw*(vis*pf);
                if(pp) {sample.diff+=pw*(vis*pg);}
            }
        }
        if(keep) {sumAfter0=sample.light;keep=false;}
        if(!go) {break;}
'''
    s=s[:i]+head+t+tail+s[j:]
if 'a' in stages:
    # Only visibilitySkipped may stop early. The scattering walk of the iceberg asks for the nearest hit with the same mask, so the early stop has its own bit.
    sub('const nearestShadow=2u|256u;','const nearestShadow=2u|256u;\nconst lastShadow=nearestShadow|0x80000000u;')
    infn('visibilitySkipped',lambda t:t.replace('nearestShadow','lastShadow'))
    infn('traverse',lambda t:t.replace('if(mask==2u) {return h;}','if(mask==2u || (mask==lastShadow && objects[id].medium.w<=1.)) {return h;}'))
open(out,'w').write(s)
