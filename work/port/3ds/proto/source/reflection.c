#include "reflection.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
static bool loadNormals(ReflectionNormals *normals,const char *path,uint32_t expected,float minimumSquared)
{
    struct {char magic[4];uint16_t version,stride;uint32_t count,reserved;} h;
    _Static_assert(sizeof(h)==16,"normal stream header");
    FILE *f=fopen(path,"rb");if (!f) return false;
    bool ok=fread(&h,sizeof(h),1,f)==1 && !memcmp(h.magic,"MSRN",4) && h.version==1 &&
            h.stride==12 && !h.reserved && h.count==expected && h.count && h.count<=60000;
    float *values=ok ? malloc(h.count*3*sizeof(float)) : NULL;
    ok=ok && values && fread(values,12,h.count,f)==h.count && fgetc(f)==EOF && !ferror(f);
    fclose(f);
    for (uint32_t i=0;ok && i<h.count;i++) {
        float length=0;
        for (unsigned k=0;k<3;k++) {float n=values[i*3+k];if (!isfinite(n)) ok=false;length+=n*n;}
        if (length<minimumSquared || length>1.01f) ok=false;
    }
    if (!ok) {free(values);return false;}
    reflectionFree(normals);normals->xyz=values;normals->count=h.count;return true;
}
bool reflectionLoad(ReflectionNormals *normals,const char *path,uint32_t expected)
{return loadNormals(normals,path,expected,0.99f);}
bool reflectionLoadStored(ReflectionNormals *normals,const char *path,uint32_t expected)
{return loadNormals(normals,path,expected,0.98f);}
void reflectionFree(ReflectionNormals *normals)
{free(normals->xyz);normals->xyz=NULL;normals->count=0;}
void reflectionPhase(float worldX,float worldZ,float phase[2])
{
    phase[0]=0.5f-0.02f*worldX;
    phase[1]=0.5f+0.02f*worldZ;
    /* Shift the whole primitive by integer periods; never wrap each corner. */
    phase[0]-=floorf(phase[0]);phase[1]-=floorf(phase[1]);
}
uint32_t reflectionIntensity(uint32_t lighting,float distanceMetric,bool selectedPlayer)
{
    if (!selectedPlayer || !isfinite(distanceMetric) || distanceMetric>=1024.0f) return 0;
    unsigned sum=(lighting&255)+((lighting>>8)&255)+((lighting>>16)&255);
    unsigned value=((sum+128)*192)>>10;
    if (distanceMetric>=1.0f) value=(unsigned)((float)value*(1.0f-(distanceMetric-1.0f)/1023.0f));
    return value*0x010101u;
}
float reflectionVisibility(float distanceSquared,float limitSquared)
{
    if (!isfinite(distanceSquared) || !isfinite(limitSquared) || distanceSquared<0 || limitSquared<=0) return 0;
    if (distanceSquared>limitSquared) distanceSquared=limitSquared;
    float nearSquared=0.1f*limitSquared;
    if (nearSquared>distanceSquared) return 0.5f+0.5f*((nearSquared-distanceSquared)/nearSquared);
    return ((limitSquared-distanceSquared)/((1.0f-0.1f)*limitSquared))*0.5f;
}
void reflectionUv(const float n[3],const float right[3],const float forward[3],float u,float v,float out[2])
{
    float x=0,z=0;
    for (unsigned k=0;k<3;k++) {x+=right[k]*n[k]*0.5f;z+=forward[k]*n[k]*0.5f;}
    out[0]=u-x;out[1]=v-z;
}
static bool unitVector(float v[3])
{
    float length=sqrtf(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]);
    if (!isfinite(length) || length<1e-12f) return false;
    for (unsigned i=0;i<3;i++) v[i]/=length;
    return true;
}
bool reflectionHighlightBasis(const float transform[16],const float eye[3],const float light[3],float basis[9])
{
    float view[3],half[3],up[3],side[3];
    for (unsigned i=0;i<3;i++) view[i]=eye[i]-transform[12+i];
    if (!unitVector(view)) return false;
    for (unsigned i=0;i<3;i++) {
        half[i]=transform[i*4]*view[0]+transform[i*4+1]*view[1]+transform[i*4+2]*view[2]+0.5f*light[i];
        /* The exported HighMap normals flip X/Z. The mesh transform already
         * handles that for half, but its up row still has world-space signs. */
        up[i]=i==1 ? transform[4+i] : -transform[4+i];
    }
    if (!unitVector(half)) return false;
    float dot=up[0]*half[0]+up[1]*half[1]+up[2]*half[2];
    for (unsigned i=0;i<3;i++) up[i]-=half[i]*dot;
    if (!unitVector(up)) return false;
    side[0]=up[1]*half[2]-up[2]*half[1];
    side[1]=up[2]*half[0]-up[0]*half[2];
    side[2]=up[0]*half[1]-up[1]*half[0];
    if (!unitVector(side)) return false;
    memcpy(basis,half,sizeof half);memcpy(basis+3,side,sizeof side);memcpy(basis+6,up,sizeof up);
    return true;
}
void reflectionHighlightVertex(const float basis[9],const float normal[3],float output[3])
{
    for (unsigned row=0;row<3;row++) {
        float sum=0;
        for (unsigned k=0;k<3;k++) sum+=basis[row*3+k]*normal[k];
        output[row]=sum*(row ? 0.5f : 1.0f);
    }
}
