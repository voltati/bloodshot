// Hardware traversal of the draws that hold still during the shutter. The
// committed distance is reported as it stands: visibility steps past a hit
// by feeding it back as `start`, so a recomputed one could hit twice.
@group(0) @binding(11) var still:acceleration_structure;
fn infinite(v:vec3f)->bool {return any((bitcast<vec3u>(v)&vec3u(0x7f800000u))==vec3u(0x7f800000u));}
// The cores round coarsely on large triangles, so a ray can hit the surface it
// starts on. A hit closer than this is tested again as in `traverse`.
const near=1.e-2;
fn exact(r:Ray,id:u32,ix:u32,start:f32,end:f32)->Hit {
    let miss=Hit(end,vec2f(0),none,none);
    let m=pose(id,0.);
    let o=(r.o-m.origin)*m.dual;
    let d=r.d*m.dual;
    let ad=abs(d);
    let kz=select(select(2u,1u,ad.y>=ad.z),0u,ad.x>=ad.y && ad.x>=ad.z);
    var kx=select(kz+1u,0u,kz==2u);
    var ky=select(kx+1u,0u,kx==2u);
    let dz=d[kz];
    if(dz==0.) {return miss;}
    if(dz<0.) {let tmp=kx;kx=ky;ky=tmp;}
    let sz=1./dz;let sx=d[kx]*sz;let sy=d[ky]*sz;
    let v0=vertexAt(indexAt(ix)).a.xyz;
    let v1=vertexAt(indexAt(ix+1u)).a.xyz;
    let v2=vertexAt(indexAt(ix+2u)).a.xyz;
    // The box walk drops a ray that leaves a wide flat triangle, where the
    // distance below is too coarse to tell. Same margin as in bvh.c.
    let low=min(v0,min(v1,v2));let high=max(v0,max(v1,v2));
    let pad=max(vec3f(1.e-7),max(abs(low),abs(high))*0x1p-20f);
    if(!overlaps(Node(low-pad,none,high+pad,none),o,inverseDirection(d),end)) {return miss;}
    let a=v0-o;let b=v1-o;let c=v2-o;
    let pa=vec2f(a[kx]-sx*a[kz],a[ky]-sy*a[kz]);
    let pb=vec2f(b[kx]-sx*b[kz],b[ky]-sy*b[kz]);
    let pc=vec2f(c[kx]-sx*c[kz],c[ky]-sy*c[kz]);
    let u=vec3f(wtEdge(pc,pb),wtEdge(pa,pc),wtEdge(pb,pa));
    if(any(u<vec3f(0)) && any(u>vec3f(0))) {return miss;}
    let det=u.x+u.y+u.z;
    if(det==0.) {return miss;}
    let t=(u.x*(sz*a[kz])+u.y*(sz*b[kz])+u.z*(sz*c[kz]))/det;
    if(!(t>start && t<=end)) {return miss;}
    return Hit(t,u.yz/det,id,ix);
}
fn hardware(r:Ray,mask:u32,start:f32,end:f32)->Hit {
    // Vulkan leaves such rays undefined, and bs_wgsl_queries drops wgpu's check.
    if(infinite(r.o) || infinite(r.d) || !(start>=0. && start<=end)) {return Hit(end,vec2f(0),none,none);}
    var q:ray_query;
    var begin=start;
    for(var j=0u;;j++) {
        // Opaque (1), plus any hit (4) for a plain shadow ray. The hardware mask is
        // one byte, which leaves out the nearestShadow flag.
        rayQueryInitialize(&q,still,RayDesc(select(1u,5u,mask==2u),mask&255u,begin,end,r.o,r.d));
        // Every triangle is opaque, so one call finishes the traversal.
        let more=rayQueryProceed(&q);
        let h=rayQueryGetCommittedIntersection(&q);
        if(h.kind==RAY_QUERY_INTERSECTION_NONE) {return Hit(end,vec2f(0),none,none);}
        let id=h.instance_custom_data;
        let ix=objects[id].mesh+3u*h.primitive_index;
        if(h.t>=near || j==4u) {return Hit(h.t,h.barycentrics,id,ix);}
        let hit=exact(r,id,ix,start,end);
        if(hit.id!=none) {return hit;}
        // The ray goes on behind the false hit, and after four of them behind `near`.
        begin=min(select(max(h.t*1.0001,h.t+1.e-6),max(near,start),j==3u),end);
    }
    return Hit(end,vec2f(0),none,none);
}
