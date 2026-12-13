#include "drive_replay.h"
#include <float.h>
#include <math.h>
#include "portmath.h"

void driveReplayInput(const Route *route, const Race *race, float laneOffset, float *steer, float *pedal)
{
    float closest=FLT_MAX,along=0,distance=0;
    for (unsigned i=0;i<route->count;i++) {
        RoutePoint a=route->points[i],b=route->points[(i+1)%route->count];
        float dx=b.x-a.x,dz=b.z-a.z,length=pmHypotf(dx,dz);
        if (length==0) continue;
        float t=fmaxf(0,fminf(1,((race->x-a.x)*dx+(race->z-a.z)*dz)/(length*length)));
        float x=a.x+t*dx-race->x,z=a.z+t*dz-race->z;
        if (x*x+z*z<closest) {closest=x*x+z*z;along=distance+t*length;}
        distance+=length;
    }
    float look=7+fmaxf(0,race->speed)*0.25f;
    RoutePoint target=routeSample(route,along+look);
    /* PTS is a map guide, not guaranteed obstacle-free lane centre. Keep a
     * diagnostic lane offset; all motion still passes through collision. */
    RoutePoint before=routeSample(route,along+look-1),after=routeSample(route,along+look+1);
    float tx=after.x-before.x,tz=after.z-before.z,n=pmHypotf(tx,tz);
    if (n>0) {target.x-=tz/n*laneOffset;target.z+=tx/n*laneOffset;}
    float alpha=remainderf(pmAtan2f(target.x-race->x,target.z-race->z)-race->yaw,2*COURSE_PI);
    float curvature=2*pmSinf(alpha)/look;
    *steer=fmaxf(-1,fminf(1,curvature/0.122f));
    float desired=fminf(22,sqrtf(7/fmaxf(fabsf(curvature),0.001f)));
    *pedal=race->speed>desired+0.5f ? -0.6f : race->speed<desired-0.5f ? 1 : 0.45f;
}
