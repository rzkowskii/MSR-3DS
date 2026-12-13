#include "contact_geometry.h"
#include <math.h>

static bool finitePoint(ContactPoint point)
{
    return isfinite(point.x) && isfinite(point.z);
}
static float dot(float nx,float nz,float dx,float dz)
{
    volatile float z=nz*dz,x=nx*dx;
    return z+x;
}
bool contactPolygonValid(const ContactPolygon *body)
{
    if (!body || !body->vertices || body->count<3 || body->count>8 || !finitePoint(body->centre) ||
        !isfinite(body->orientationCos) ||
        !isfinite(body->orientationSin) || !isfinite(body->extentX) || !isfinite(body->extentZ) ||
        body->extentX<=0 || body->extentZ<=0) return false;
    /* Native data supplies a convex polygon; reject malformed source packets
     * rather than indexing a zero-length side or accepting reversed winding.
     * j = (i+1) % count and k = (i+2) % count, kept without a division (ARM11 has no divide instruction). */
    bool turn=false;
    for (uint32_t i=0,j=1,k=2;i<body->count;i++) {
        ContactPoint p=body->vertices[i],q=body->vertices[j],r=body->vertices[k];
        if (!finitePoint(p) || (p.x==q.x && p.z==q.z)) return false;
        float cross=(q.x-p.x)*(r.z-q.z)-(q.z-p.z)*(r.x-q.x);
        if (!isfinite(cross) || cross<0) return false;
        turn|=cross>0;
        j=j+1==body->count?0:j+1;k=k+1==body->count?0:k+1;
    }
    return turn;
}
ContactOverlap contactEdgeOverlap(const ContactPolygon *body,ContactPoint a,ContactPoint b)
{
    return contactEdgeOverlapPrepared(body,contactPolygonValid(body),a,b);
}
/* Same result as contactEdgeOverlap when bodyValid == contactPolygonValid(body) and *body has not changed since. Every early
 * exit of the original returns CONTACT_OVERLAP_INVALID and has no side effect, so their order does not matter. */
ContactOverlap contactEdgeOverlapPrepared(const ContactPolygon *body,bool bodyValid,ContactPoint a,ContactPoint b)
{
    if (!bodyValid || !finitePoint(a) || !finitePoint(b) || (a.x==b.x && a.z==b.z)) return CONTACT_OVERLAP_INVALID;
    float ax=a.x-body->centre.x,az=a.z-body->centre.z;
    float bx=b.x-body->centre.x,bz=b.z-body->centre.z;
    volatile float azCos=body->orientationCos*az,bzCos=body->orientationCos*bz;
    float laX=body->orientationSin*ax-azCos,lbX=body->orientationSin*bx-bzCos;
    float laZ=dot(body->orientationCos,body->orientationSin,ax,az);
    float lbZ=dot(body->orientationCos,body->orientationSin,bx,bz);
    float ex=body->extentX+0.5f,ez=body->extentZ+0.5f;
    if ((laX < -ex && lbX < -ex) || (laX>ex && lbX>ex) ||
        (laZ < -ez && lbZ < -ez) || (laZ>ez && lbZ>ez)) return CONTACT_OVERLAP_MISS;
    ContactPoint previous=body->vertices[body->count-1];
    for (uint32_t i=0;i<body->count;i++) {
        ContactPoint current=body->vertices[i];
        float nx=previous.z-current.z,nz=current.x-previous.x;
        float inverse=1.0f/sqrtf(dot(nx,nz,nx,nz));
        nx*=inverse;nz*=inverse;
        float da=dot(nx,nz,a.x-current.x,a.z-current.z);
        float db=dot(nx,nz,b.x-current.x,b.z-current.z);
        if (da < -0.5f && db < -0.5f) return CONTACT_OVERLAP_MISS;
        previous=current;
    }
    float nx=b.z-a.z,nz=a.x-b.x;
    float inverse=1.0f/sqrtf(dot(nx,nz,nx,nz));
    nx*=inverse;nz*=inverse;
    unsigned sides=0;
    for (uint32_t i=0;i<body->count;i++) {
        ContactPoint point=body->vertices[i];
        float projection=dot(nx,nz,point.x-a.x,point.z-a.z);
        if (projection<0.5f) sides|=1;
        if (projection>-0.5f) sides|=2;
    }
    return sides==1 || sides==2 ? CONTACT_OVERLAP_MISS : CONTACT_OVERLAP_HIT;
}
