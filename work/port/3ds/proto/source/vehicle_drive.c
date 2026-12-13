#include "vehicle_drive.h"
#include <math.h>
#include <limits.h>
/* SH-4 FMAC: the product is rounded, then added (the oracle does not fuse). */
static float fmac(float acc,float a,float b)
{
    volatile float p=a*b;return acc+p;
}
/* 0x8c02bfb6: FIPR of the first three lanes, fourth lane zero; the oracle sums lane by lane (exact IEEE). */
static float dot3(const float a[3],const float b[3])
{
    volatile float x=a[0]*b[0],y=a[1]*b[1],z=a[2]*b[2];
    float sum=0.0f;sum=sum+x;sum=sum+y;sum=sum+z;sum=sum+0.0f;
    return sum;
}
/* SH-4 FTRC: truncate toward zero, saturating. */
static int ftrc(float v)
{
    if (v>=2147483648.0f) return INT_MAX;
    if (v<=-2147483648.0f) return INT_MIN;
    if (v!=v) return INT_MIN;
    return (int)v;
}
float vehicleClutchSlip(float groundRpm,float engineRpm)
{
    float d=groundRpm-engineRpm;d=d+300.0f;       /* [0x8c1075f8] */
    if (d>0.0f) return 0.0f;
    float inv=1.0f/2000.0f;                      /* 1/[0x8c1075fc] */
    float r=(-d)*inv;
    if (r>1.0f) r=1.0f;
    return r;
}
float vehicleSoftClamp(float x,float a,float w)
{
    if (a>x) return x;
    if (x>a+w) return 1.0f;
    float q=1.0f-a,xa=x-a,w2=w*w,r=q-w,xa2=xa*xa;
    float e=w*r;e=e*3.0f;                         /* [0x8c0ac338] = 3.0 */
    float t=fmac(w,2.0f,r);t=t*xa;
    float f=e-t;f=f+w2;
    float d=w*w2;float k=xa2/d;
    return fmac(x,k,f);
}
float vehicleSlipLimit(float a,float b,float c)
{
    float diff=a-b;
    float scale=300.0f;scale=scale*c;             /* [0x8c107600] = 300.0 */
    float mag,sign;
    if (diff>0.0f) {mag=diff;sign=1.0f;} else {mag=-diff;sign=-1.0f;}
    float x=mag/scale;
    float y=vehicleSoftClamp(x,0.8f,0.4f);        /* [0x8c0aae04], [0x8c0aae00] */
    y=y*scale;
    return y*sign;
}
float vehicleSoftLimit(float x,float s,float a,float w)
{
    float ss=s*s;
    if (1e-5f>ss) return 0.0f;                    /* [0x8c0ac33c] */
    float r=x/s;
    if (r>0.0f) {float c=vehicleSoftClamp(r,a,w);return c*s;}
    float c=vehicleSoftClamp(-r,a,w);c=c*s;return -c;
}
int vehicleWheelDriven(const VehicleDrive *car,int idx)
{
    int m=car->drivetrain;
    if (m==1) return idx<2;
    if (m==2) return idx>=2;
    return 1;
}
float vehicleSpringForce(const VehicleDrive *car,const VehicleWheelSpring *w,float x)
{
    float t=w->position-x;t=t+(-0.13f);t=t*w->springRate;   /* [0x8c0ac700] */
    float v=w->position-w->previous;v=v*w->damperRate;v=v*car->damperScale;
    float r=fmac(v,car->springScale,t);
    if (0.0f>r) r=0.0f;
    return r;
}
float vehicleBumpHeight(const float p[3])
{
    float s=0.01f;                                /* [0x8c0f74ec] */
    float a=p[0]*s,b=p[2]*s;
    int ia=ftrc(a);
    float sum=a+b,diff=b-a;
    float c=sum*0.0101f;
    int ib=ftrc(b);
    float d=diff*0.0101f;
    int ic=ftrc(c),id=ftrc(d);
    float fa=a-(float)ia,fb=b-(float)ib;
    float n=fa+fb;
    float fc=c-(float)ic;n=n+fc;
    float fd=d-(float)id;n=n+fd;
    return n*0.005f;                              /* [0x8c0f7468] */
}
float vehicleDriveFactor(const VehicleDrive *car,float groundRpm,float engineRpm,float wheelAvg,float lateral,float speedSq,float pedal)
{
    float p=pedal;
    float slip=vehicleClutchSlip(groundRpm,engineRpm);
    float f=slip+p;f=f+(-1.0f);
    if (0.0f>f) f=0.0f; else if (f>1.0f) f=1.0f;
    if (car->gear>=1 && wheelAvg>0.0f) f=p;
    if (car->gear<0) f=0.0f;
    if (car->launchGain!=0.0f && car->gear>=1) {
        float a=dot3(car->displacement,car->forwardAxis);
        if (0.0f>a) a=-a;
        float den=0.2f;den=den+9.99999997e-07f;     /* [0x8c107604] + pool 0x358637bd */
        float l=a/den;l=-l;l=l+1.0f;
        if (0.0f>l) l=0.0f;
        if (p>0.9f) {
            float q=p+(-0.9f);
            l=l*q;l=l*car->launchGain;
            f=fmac(f,10.0f,l);
        }
    }
    if (car->gear>1) {
        float r=lateral*lateral;r=r/speedSq;
        if (0.1f>r) f=0.0f;
    }
    return f;
}
