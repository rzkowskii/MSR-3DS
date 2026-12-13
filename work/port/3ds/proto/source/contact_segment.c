#include "contact_geometry.h"
#include <math.h>
static bool finitePoint(ContactPoint p) {return isfinite(p.x) && isfinite(p.z);}
static float dot(ContactPoint a,ContactPoint b)
{
    volatile float z=a.z*b.z,x=a.x*b.x;
    return z+x;
}
ContactUpdate contactSegment(ContactManifold *out,ContactPoint centre,
                              ContactPoint normal,ContactPoint a,ContactPoint b,ContactPoint point)
{
    if (!out || !isfinite(out->distanceSquared) || out->distanceSquared<0 || !finitePoint(centre) ||
        !finitePoint(normal) || !finitePoint(a) || !finitePoint(b) || !finitePoint(point) ||
        (a.x==b.x && a.z==b.z)) return CONTACT_INVALID;
    ContactPoint segment={b.x-a.x,b.z-a.z},relative={point.x-a.x,point.z-a.z};
    float projection=dot(segment,relative),lengthSquared=dot(segment,segment);
    if (!isfinite(projection) || !isfinite(lengthSquared)) return CONTACT_INVALID;
    if (projection<0 || projection>lengthSquared) return CONTACT_UNCHANGED;
    float distance=dot(normal,relative),squared=distance*distance;
    if (!isfinite(squared)) return CONTACT_INVALID;
    if (squared>out->distanceSquared) return CONTACT_UNCHANGED;
    ContactManifold candidate=*out;
    candidate.distanceSquared=squared;
    candidate.worldOffset=(ContactPoint){point.x-centre.x,point.z-centre.z};
    volatile float x=normal.x*distance,z=normal.z*distance;
    candidate.bodyOffset=(ContactPoint){candidate.worldOffset.x-x,candidate.worldOffset.z-z};
    candidate.normal=normal;
    if (!finitePoint(candidate.worldOffset) || !finitePoint(candidate.bodyOffset)) return CONTACT_INVALID;
    *out=candidate;return CONTACT_UPDATED;
}
