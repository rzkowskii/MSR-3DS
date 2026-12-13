#include "drive_aipath.h"
#include <math.h>
#include <stdlib.h>
#include "portmath.h"

bool driveRouteFromAiPath(Route *out, const AiPath *path, float halfWidth)
{
    if (!path || !path->base || path->count<3) return false;
    RoutePoint *points=malloc((size_t)path->count*sizeof *points);
    if (!points) return false;
    for (int32_t i=0;i<path->count;i++) {
        const uint8_t *s=path->base+(size_t)i*AI_SEG_SIZE;
        points[i]=(RoutePoint){aiSegF(s,0x00),aiSegF(s,0x08)};
        if (!isfinite(points[i].x) || !isfinite(points[i].z)) {free(points);return false;}
        /* Only offset a stretch that hugs the same edge for at least one full segment.
         * Moving a single apex makes a kink in the line the driver looks ahead along. */
        float left=aiSegF(s,0x14),right=-aiSegF(s,0x18);
        if (halfWidth>0 && left>0 && right>0 && left+right>=2*halfWidth && (left<halfWidth || right<halfWidth)) {
            const uint8_t *prev=path->base+(size_t)(i ? i-1 : path->count-1)*AI_SEG_SIZE;
            const uint8_t *next=path->base+(size_t)(i+1==path->count ? 0 : i+1)*AI_SEG_SIZE;
            float before=right<halfWidth ? -aiSegF(prev,0x18) : aiSegF(prev,0x14);
            float after=right<halfWidth ? -aiSegF(next,0x18) : aiSegF(next,0x14);
            if (!((before>0 && before<halfWidth) || (after>0 && after<halfWidth))) continue;
            float dx=aiSegF(next,0)-aiSegF(prev,0),dz=aiSegF(next,8)-aiSegF(prev,8);
            float len=pmHypotf(dx,dz);
            float offset=right<halfWidth ? halfWidth-right : left-halfWidth;
            if (len>0) {
                points[i].x+=dz/len*offset;
                points[i].z-=dx/len*offset;
            }
        }
    }
    float length=0;
    for (int32_t i=0;i<path->count;i++) {
        RoutePoint a=points[i],b=points[(i+1)%path->count];
        length+=pmHypotf(b.x-a.x,b.z-a.z);
    }
    routeFree(out);
    *out=(Route){.points=points,.count=(unsigned)path->count,.length=length};
    return true;
}
