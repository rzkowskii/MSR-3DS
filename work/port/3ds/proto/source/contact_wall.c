#include "contact_wall.h"
#include <math.h>
static float mulAdd(float a,float b,float c,float d){volatile float p=c*d,q=a*b;return p+q;} /* a*b added to c*d: fmul then fmac */
static bool fin(float v){return isfinite(v);}
bool contactWallBuild(ContactWall *out,const ContactWallBody *body,ContactPoint a,ContactPoint b)
{
    if (!out || !body || body->count==0 || !body->vertices) return false;
    ContactPoint ref=body->reference;
    ContactPoint wa={a.x+ref.x,a.z+ref.z},wb={b.x+ref.x,b.z+ref.z};
    float dx=wb.x-wa.x,dz=wa.z-wb.z;
    float sq=mulAdd(dz,dz,dx,dx);
    if (!fin(sq) || sq<=0) return false;
    float inv=1.0f/sqrtf(sq); /* native fsrra */
    float tx=dx*inv,tz=dz*inv;
    ContactWall w=*out;
    w.manifold.distanceSquared=100000000.0f;
    for (uint32_t i=0,prev=body->count-1;i<body->count;prev=i++) {
        ContactPoint cur=body->vertices[i],pv=body->vertices[prev];
        if (contactNearest(&w.manifold,ref,cur,wa)==CONTACT_INVALID) return false;
        if (contactNearest(&w.manifold,ref,cur,wb)==CONTACT_INVALID) return false;
        float ex=cur.z-pv.z,ez=pv.x-cur.x;
        float esq=mulAdd(ex,ex,ez,ez);
        if (!fin(esq) || esq<=0) return false;
        float einv=1.0f/sqrtf(esq),nx=ex*einv,nz=ez*einv;
        if (contactSegment(&w.manifold,ref,(ContactPoint){nx,nz},cur,pv,wa)==CONTACT_INVALID) return false;
        if (contactSegment(&w.manifold,ref,(ContactPoint){nx,nz},cur,pv,wb)==CONTACT_INVALID) return false;
        /* Reciprocal branch: native passes the body/world output slots swapped. */
        ContactManifold swapped=w.manifold;
        swapped.bodyOffset=w.manifold.worldOffset;swapped.worldOffset=w.manifold.bodyOffset; /* native output slot 1 is +0x30 */
        if (contactSegment(&swapped,ref,(ContactPoint){tz,tx},wa,wb,cur)==CONTACT_INVALID) return false;
        w.manifold.distanceSquared=swapped.distanceSquared;w.manifold.normal=swapped.normal;
        w.manifold.worldOffset=swapped.bodyOffset;w.manifold.bodyOffset=swapped.worldOffset;
    }
    ContactPoint n=w.manifold.normal,p=body->position;
    float side=mulAdd(n.z,wa.z-p.z,n.x,wa.x-p.x);
    if (0>side){w.manifold.normal.x=-n.x;w.manifold.normal.z=-n.z;n=w.manifold.normal;}
    float mn=1.0e9f,mx=-1.0e9f;
    for (uint32_t i=0;i<body->count;i++) {
        float px=body->vertices[i].x-p.x,pz=body->vertices[i].z-p.z;
        float v=mulAdd(n.z,pz,n.x,px);
        if (mn>v) mn=v;
        if (v>mx) mx=v;
    }
    w.extentMin=mn+-0.5f;w.extentMax=mx+0.5f;
    float da=mulAdd(n.z,a.z,n.x,a.x),db=mulAdd(n.z,b.z,n.x,b.x);
    if (da>db){float t=da;da=db;db=t;}
    w.wallMin=da;w.wallMax=db;
    if (!fin(w.extentMin)||!fin(w.extentMax)||!fin(w.wallMin)||!fin(w.wallMax)||
        !fin(w.manifold.normal.x)||!fin(w.manifold.normal.z)) return false;
    *out=w;return true;
}
