#include "contact_geometry.h"
#include <math.h>
static bool finitePoint(ContactPoint point)
{
    return isfinite(point.x) && isfinite(point.z);
}
ContactUpdate contactNearest(ContactManifold *manifold,ContactPoint centre,
                              ContactPoint bodyPoint,ContactPoint worldPoint)
{
    if (!manifold || !isfinite(manifold->distanceSquared) || manifold->distanceSquared<0 ||
        !finitePoint(centre) || !finitePoint(bodyPoint) || !finitePoint(worldPoint)) return CONTACT_INVALID;
    float dx=worldPoint.x-bodyPoint.x,dz=worldPoint.z-bodyPoint.z;
    volatile float xSquared=dx*dx,zSquared=dz*dz;
    float squared=zSquared+xSquared;
    if (!isfinite(squared)) return CONTACT_INVALID;
    if (squared>=manifold->distanceSquared) return CONTACT_UNCHANGED;
    if (squared==0) return CONTACT_INVALID;
    float inverse=1.0f/sqrtf(squared);
    ContactManifold candidate={.distanceSquared=squared,
        .bodyOffset={bodyPoint.x-centre.x,bodyPoint.z-centre.z},
        .worldOffset={worldPoint.x-centre.x,worldPoint.z-centre.z},
        .normal={dx*inverse,dz*inverse}};
    if (!finitePoint(candidate.bodyOffset) || !finitePoint(candidate.worldOffset) ||
        !finitePoint(candidate.normal)) return CONTACT_INVALID;
    *manifold=candidate;
    return CONTACT_UPDATED;
}
