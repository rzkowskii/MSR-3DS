#include "vehicle_wallprobe.h"
#include <math.h>
#include <string.h>
/* Constants are kept as the original IEEE bit patterns. */
static float constf(uint32_t b){float f;memcpy(&f,&b,4);return f;}
#define K_EPS_DIR   constf(0x33d6bf95u)  /* literal at 0x8c032ab8, 1.0000000117e-7 added to the heading length */
#define K_FSCA      constf(0x45a2f8e0u)  /* literal at 0x8c032be0, 5215.109375: steer value to 1/65536 turn units */
#define K_TWO_PI    constf(0x40c90fdbu)  /* Ghidra's FSCA model constant 6.2831855 */
#define K_TURN      constf(0x47800000u)  /* 65536.0 */
const VehicleWallTune vehicleWallShippedTune={0.25f,0.0f,0.0f,0.0f}; /* 0x8c0f1bf4 .. 0x8c0f1c00 in the static image */

/* Every product goes through a volatile so a compiler may not fuse it into the following add (SH-4 FMAC is modelled as
 * a rounded multiply followed by a rounded add, like the oracle). */
static float fmul(float a,float b){volatile float p=a*b;return p;}
static float fadd(float a,float b){volatile float s=a+b;return s;}
static float fsub(float a,float b){volatile float s=a-b;return s;}
static float fdiv(float a,float b){volatile float q=a/b;return q;}
/* FTRC: truncate towards zero. In range this is exact and verified. Out of range the SH-4 saturates (assumed here: NaN and
 * positive overflow 0x7fffffff, negative overflow 0x80000000). The oracle (Ghidra's float to int model) instead wraps a
 * finite out of range value to its low 32 bits, saturates infinities and values >= 9.2e18, and turns NaN into 0; build with
 * VEHICLE_WALL_ORACLE_FTRC to get that model (used by the check for steer values beyond +-411775.9 (5215.109375 * steer outside int32;
 * the steering angle of a car is a small number, so this never occurs in the game). */
#ifdef VEHICLE_WALL_ORACLE_FTRC
static int32_t ftrc(float v)
{
    if (v!=v) return 0;
    if (v>=2147483648.0f||v<=-2147483648.0f) {
        if (v>=9.2e18f) return 0x7fffffff;
        if (v<=-9.2e18f) return (int32_t)0x80000000u;
        return (int32_t)(uint32_t)(uint64_t)(int64_t)v;
    }
    return (int32_t)v;
}
#else
static int32_t ftrc(float v)
{
    if (v!=v) return 0x7fffffff;
    if (v>=2147483648.0f) return 0x7fffffff;
    if (v<=-2147483648.0f) return (int32_t)0x80000000u;
    return (int32_t)v;
}
#endif
/* 0x8c02bfb6: FIPR with the fourth lane zero on both sides: products rounded, summed lane 0..3 starting from 0. */
static float dot3(const float a[3],const float b[3])
{
    volatile float p0=a[0]*b[0],p1=a[1]*b[1],p2=a[2]*b[2],p3=0.0f*0.0f;
    float sum=0.0f;sum=sum+p0;sum=sum+p1;sum=sum+p2;sum=sum+p3;
    return sum;
}
/* FSCA model of the oracle: angle = (2pi * (x & 0xffff)) / 65536 in float arithmetic, sin/cos in double rounded to float. */
static void fsca(int32_t fpul,float *s,float *c)
{
    float angle=(float)(uint32_t)(fpul&0xffff);
    angle=fdiv(fmul(K_TWO_PI,angle),K_TURN);
    *s=(float)sin((double)angle);
    *c=(float)cos((double)angle);
}

/* 0x8c097844 = 0x8c097690 (translation) + 0x8c097728 (rows 0..2), dst = b composed with a. */
void vehicleWallMatrixMul(float dst[16],const float a[16],const float b[16])
{
    float t0=a[12],t1=a[13],t2=a[14];
    t0=fadd(fmul(b[12],a[0]),t0);t1=fadd(fmul(b[12],a[1]),t1);t2=fadd(fmul(b[12],a[2]),t2);
    t0=fadd(fmul(b[13],a[4]),t0);t1=fadd(fmul(b[13],a[5]),t1);t2=fadd(fmul(b[13],a[6]),t2);
    t0=fadd(fmul(b[14],a[8]),t0);t1=fadd(fmul(b[14],a[9]),t1);t2=fadd(fmul(b[14],a[10]),t2);
    dst[12]=t0;dst[13]=t1;dst[14]=t2;
    for (int r=0;r<3;r++) {
        const float *br=b+4*r;float *o=dst+4*r;
        float x=fmul(a[0],br[0]),y=fmul(a[1],br[0]),z=fmul(a[2],br[0]);
        x=fadd(fmul(br[1],a[4]),x);y=fadd(fmul(br[1],a[5]),y);z=fadd(fmul(br[1],a[6]),z);
        x=fadd(fmul(br[2],a[8]),x);y=fadd(fmul(br[2],a[9]),y);z=fadd(fmul(br[2],a[10]),z);
        o[0]=x;o[1]=y;o[2]=z;
    }
}

int32_t vehicleWallProbeWrapper(const float m[16],const float ext[3],float normalOut[3],float pointOut[3],VehicleWallQueryFn query,void *ctx)
{
    float dx=m[8],dz=m[10];
    float t=fmul(dz,dz);t=fadd(fmul(dx,dx),t);
    t=sqrtf(t);t=fadd(t,K_EPS_DIR);
    float inv=fdiv(1.0f,t);
    dz=fmul(dz,inv);dx=fmul(dx,inv);
    VehicleWallHit hit;memset(&hit,0,sizeof hit);
    int32_t r=query(ctx,m+12,dx,dz,ext[0],ext[2],&hit);
    if (r!=2) return 0;
    if (normalOut) {normalOut[0]=hit.normal[0];normalOut[1]=hit.normal[1];normalOut[2]=hit.normal[2];}
    if (pointOut) {pointOut[0]=hit.point[0];pointOut[1]=hit.point[1];pointOut[2]=hit.point[2];}
    return 1;
}

void vehicleWallProbe(VehicleWallCar *car,const VehicleWallSpec *spec,const VehicleWallTune *tuneIn,VehicleWallQueryFn query,void *ctx)
{
    const VehicleWallTune tune=tuneIn?*tuneIn:vehicleWallShippedTune;
    float ext[3];
    ext[0]=spec->hullHalfX;ext[1]=0.0f;ext[2]=spec->hullHalfZ;
    /* whole car gate: the hull rectangle at the car position */
    if (!vehicleWallProbeWrapper(car->matrix,ext,0,0,query,ctx)) {
        for (int j=0;j<4;j++) car->wheel[j].latch&=~1u;
        return;
    }
    const float d0[3]={car->velocity[0],0.0f,car->velocity[2]};
    ext[0]=spec->wheelHalfX;ext[2]=spec->wheelHalfZ;
    for (int j=0;j<4;j++) {
        VehicleWallWheel *w=&car->wheel[j];
        float steer=(j==1?car->wheel[0].steer:w->steer);
        int32_t ang=ftrc(fmul(steer,K_FSCA));
        float s,c;fsca(ang,&s,&c);
        float xoff=(j&1)?car->halfTrack:-car->halfTrack;
        float zoff=(j&2)?car->rearZ:car->frontZ;
        const float zero=0.0f,one=1.0f;
        float local[16]={
            c,0.0f,-s,0.0f,
            -fmul(zero,s),one,-fmul(zero,c),0.0f,
            fmul(one,s),zero,fmul(one,c),0.0f,
            xoff,w->hubY,zoff,1.0f};
        float world[16];
        memset(world,0,sizeof world);
        vehicleWallMatrixMul(world,car->matrix,local);
        float n[3]={0,0,0},p[3]={0,0,0};
        if (!vehicleWallProbeWrapper(world,ext,n,p,query,ctx)) {w->latch&=~1u;continue;}
        if (w->latch&1u) continue;                                   /* response only on the first tick of a contact */
        if (!(dot3(n,d0)>0.0f)) continue;                            /* must be moving into the wall */
        float g=fabsf(dot3(n,&world[8]));
        if (car->contactFlags!=1) {car->contactX=p[0];car->contactZ=p[2];}
        w->latch|=1u;
        const float d1[3]={car->velocity[0],0.0f,car->velocity[2]};
        float dn=dot3(d1,n);
        float v[3];v[0]=fmul(dn,n[0]);v[1]=0.0f;v[2]=fmul(dn,n[2]);
        float r[3]={fsub(p[0],car->matrix[12]),fsub(p[1],car->matrix[13]),fsub(p[2],car->matrix[14])};
        float tau=fsub(fmul(r[2],v[0]),fmul(v[2],r[0]));
        float sc=fabsf(fmul(tau,tune.yawGlance));
        if (sc>tune.yawCap) tau=fmul(tau,fdiv(tune.yawCap,sc));
        if (tune.glance>g) {                                         /* glancing: slide along the wall */
            for (int k=0;k<3;k++) car->matrix[12+k]=fadd(fmul(-1.0f,v[k]),car->matrix[12+k]);
            car->angular[1]=fadd(fmul(tune.yawGlance,tau),car->angular[1]);
            if (car->contactFlags!=1) car->contactFlags=2;
        } else {                                                     /* head-on */
            car->angular[1]=fadd(fmul(tune.yawHead,tau),car->angular[1]);
            if (car->contactFlags!=1) car->contactFlags=4;
        }
    }
}
