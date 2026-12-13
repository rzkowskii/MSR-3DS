#include "contact_geometry.h"
#include <math.h>
#include <string.h>
bool contactLocalRectangle(ContactPoint vertices[4],float extentX,float extentZ)
{
    if (!vertices || !isfinite(extentX) || !isfinite(extentZ) || extentX<=0.5f || extentZ<=0.5f)
        return false;
    float left=0.5f-extentX,right=extentX-0.5f;
    float back=0.5f-extentZ,front=extentZ-0.5f;
    ContactPoint result[4]={{left,back},{right,back},{right,front},{left,front}};
    memcpy(vertices,result,sizeof result);
    return true;
}
bool contactWorldVertices(ContactPoint *world,const ContactPoint *local,uint32_t count,
                            ContactPoint centre,float orientationCos,float orientationSin)
{
    if (!world || !local || count<3 || count>8 || !isfinite(centre.x) || !isfinite(centre.z) ||
        !isfinite(orientationCos) || !isfinite(orientationSin)) return false;
    ContactPoint candidate[8];
    for (uint32_t i=0;i<count;i++) {
        if (!isfinite(local[i].x) || !isfinite(local[i].z)) return false;
        volatile float xx=local[i].x*orientationSin,xz=local[i].z*orientationCos;
        volatile float zx=orientationCos*local[i].x,zz=local[i].z*orientationSin;
        candidate[i]=(ContactPoint){(centre.x+xx)+xz,(centre.z-zx)+zz};
        if (!isfinite(candidate[i].x) || !isfinite(candidate[i].z)) return false;
    }
    memcpy(world,candidate,count*sizeof *world);
    return true;
}
