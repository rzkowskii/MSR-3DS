#include "vehicle_orient.h"
#include <math.h>
#include <string.h>
/* Constants are kept as the original IEEE bit patterns: the game's 0.01 table word (0x8c0f7470) differs from the
 * 0.01 literal in the code pool (0x3c23d70a), so decimal literals would not be faithful. */
static float constf(uint32_t b){float f;memcpy(&f,&b,4);return f;}
#define K_TABLE_0_01 constf(0x3c23d70bu)  /* 0x8c0f7470 */
#define K_POOL_0_01  constf(0x3c23d70au)  /* literal at 0x8c0ac5fc */
#define K_MOVING     constf(0x391d4952u)  /* 0x8c0f7474, 1.5e-4 */
#define K_STOPPED    constf(0x377ba882u)  /* 0x8c0f7478, 1.5e-5 */
#define K_YAW_SMALL  constf(0x38d1b717u)  /* 0x8c0f747c, 1e-4 */
#define K_YAW_ZERO   constf(0x322bcc76u)  /* 0x8c0f7480, 1e-8 */
#define K_0_3        constf(0x3e99999au)
#define K_0_9        constf(0x3f666666u)
#define FLOAT_0_2    constf(0x3e4ccccdu)

/* FIPR is the inner product of two 4-lane vectors with lane 3 zero on both sides: products rounded, summed lane by lane
 * starting from 0 (the oracle's exact-IEEE FIPR). */
static float dot3(const float a[3],const float b[3])
{
    volatile float p0=a[0]*b[0],p1=a[1]*b[1],p2=a[2]*b[2],p3=0.0f*0.0f;
    float sum=0.0f;sum=sum+p0;sum=sum+p1;sum=sum+p2;sum=sum+p3;
    return sum;
}
/* 0x8c02bfcc */
float vehicleLength3(const float v[3])
{
    float sum=dot3(v,v);
    return sqrtf(sum);
}
/* 0x8c0974a4: out = a + s*b (FMAC: product then add). Aliasing out with a is allowed. */
static void vehicleMadd(float out[3],const float a[3],const float b[3],float s)
{
    for (int i=0;i<3;i++){volatile float t=s*b[i];out[i]=a[i]+t;}
}
/* 0x8c02bfdc: out = in * (1/sqrt(|in|^2)), in place allowed. */
static void normalise3(float v[3])
{
    float s=sqrtf(dot3(v,v));
    float inv=1.0f/s;
    for (int i=0;i<3;i++){volatile float t=v[i]*inv;v[i]=t;}
}
/* 0x8c0aa0e8 */
float vehicleHorizontalSpeed(const VehicleOrient *car)
{
    float h[3];
    h[0]=car->velocity[0];h[1]=0.0f;h[2]=car->velocity[2];
    if (h[0]==0.0f && h[2]==0.0f) return 0.0f;
    return vehicleLength3(h);
}
/* 0x8c0975b2 reads the updated vector before projecting each component. */
static void rejectInPlace(float v[3],const float axis[3])
{
    for (int i=0;i<3;i++){
        float d=dot3(v,axis);
        volatile float t=axis[i]*d;v[i]=v[i]-t;
    }
}

static void crossRows(float r0[3],const float r1[3],const float r2[3])
{
    volatile float a0=r1[1]*r2[2],b0=r2[1]*r1[2];
    volatile float a1=r1[2]*r2[0],b1=r2[2]*r1[0];
    volatile float a2=r1[0]*r2[1],b2=r2[0]*r1[1];
    r0[0]=a0-b0;r0[1]=a1-b1;r0[2]=a2-b2;
}

/* 0x8c094f90 */
void vehicleOrthonormalise(VehicleOrient *car)
{
    float *m=car->matrix,*r1=m+4,*r2=m+8;
    normalise3(r2);
    rejectInPlace(r1,r2);
    normalise3(r1);
    crossRows(m,r1,r2);
}

/* 0x8c0978de, after the body solver imports a heading. */
void vehicleOrthonormaliseUpFirst(VehicleOrient *car)
{
    float *m=car->matrix,*r1=m+4,*r2=m+8;
    normalise3(r1);
    rejectInPlace(r2,r1);
    normalise3(r2);
    normalise3(r1);
    crossRows(m,r1,r2);
}
/* 0x8c094fce */
void vehicleRotateBasis(VehicleOrient *car,const float omega[3])
{
    float *m=car->matrix;
    float w0=omega[0],w1=omega[1],w2=omega[2];
    vehicleMadd(m+8,m+8,m+4,w0);
    vehicleMadd(m+8,m+8,m,-w1);
    vehicleMadd(m+4,m+4,m,w2);
    vehicleOrthonormalise(car);
}
void vehicleIntegrateOrientation(VehicleOrient *car){vehicleRotateBasis(car,car->angularVelocity);}
/* 0x8c0ac470 */
void vehicleLowSpeedHold(VehicleOrient *car,int32_t startWord)
{
    float *m=car->matrix,*v=car->velocity;
    float vx=v[0],vz=v[2];
    float vlat,vfwd;
    { volatile float p=vz*m[2],q=vx*m[0];vlat=p+q; }
    { volatile float p=vz*m[10],q=vx*m[8];vfwd=p+q; }
    float lat2=vlat*vlat,fwd2=vfwd*vfwd;
    float sp2=lat2+fwd2;
    float k=(K_TABLE_0_01-sp2)/K_TABLE_0_01;
    car->flags=0;
    if (k>0.0f) {
        float d=(startWord==0)?1.0f:FLOAT_0_2;
        if (K_0_3>fabsf(car->steer) || K_0_3>car->pedalA) {
            float yaw=car->angularVelocity[1];
            if (K_YAW_SMALL>yaw*yaw) {float t=1.0f-d;car->angularVelocity[1]=yaw*t;}
        }
        if (!(sp2>K_TABLE_0_01)) {
            if (K_TABLE_0_01>lat2) {vlat=vlat*d;vehicleMadd(v,v,m,-vlat);}
            if (K_TABLE_0_01>fwd2 && K_POOL_0_01>car->pedalA*car->pedalA) {vfwd=vfwd*d;vehicleMadd(v,v,m+8,-vfwd);}
        }
    }
    if ((sp2>K_MOVING || K_0_9>car->field210) && sp2>K_STOPPED) car->flags&=~1u;
    else if (!(car->pedalA>K_0_3 && K_0_3>car->field210)) {v[0]=0.0f;v[2]=0.0f;car->flags|=1u;}
    {
        float yaw=car->angularVelocity[1];
        if (K_YAW_ZERO>yaw*yaw) {car->angularVelocity[1]=0.0f;car->flags|=2u;} else car->flags&=~2u;
    }
}
