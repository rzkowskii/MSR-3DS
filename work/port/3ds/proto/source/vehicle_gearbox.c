#include "vehicle_gearbox.h"
#include <math.h>
/* Constants from the original: 0x8c0f7420 (upshift margin) and 0x8c0f7424 (downshift margin) both hold 50.0f;
 * 3600.0f and 1609.3f are literals in each function's pool (mph -> units per tick). */
#define VEHICLE_UPSHIFT_MARGIN 50.0f
#define VEHICLE_DOWNSHIFT_MARGIN 50.0f
/* Like the engine port: the oracle's FIPR is exact IEEE, so sums are accumulated lane by lane with separate products. */
static float dot3(const float a[3],const float b[3])
{
    volatile float p0=a[0]*b[0],p1=a[1]*b[1],p2=a[2]*b[2];
    float sum=0.0f;sum=sum+p0;sum=sum+p1;sum=sum+p2;sum=sum+0.0f;
    return sum;
}
/* 2 mph in units per tick: (1609.3 / (3600 * rate)) * 2 */
static float lowSpeed(const VehicleGearbox *c)
{
    float d=c->tickRate*3600.0f;
    float thr=1609.3f/d;
    return thr*2.0f;
}
float vehicleGearRatio(const VehicleGearbox *c,int idx){return c->ratio[idx];}
void vehicleSetGear(VehicleGearbox *c,int g)
{
    int t;
    if (c->gear==0){c->gear=g;c->targetGear=g;t=c->shiftLength;}
    else {c->targetGear=g;t=c->shiftLength-1;}
    c->shiftTimer=t;
}
float vehicleHorizontalSpeed(const VehicleGearbox *c)
{
    const float *d=c->engine.displacement;
    if (d[0]==0.0f && d[2]==0.0f) return 0.0f;
    const float v[3]={d[0],0.0f,d[2]};
    return sqrtf(dot3(v,v));
}
void vehicleGearControl(VehicleGearbox *c)
{
    float speed=vehicleHorizontalSpeed(c);
    float dot=dot3(c->engine.displacement,c->forward);
    if (dot>0.0f) speed=-speed;                       /* signed speed along the forward row */
    if (c->autoFlag!=0){
        if ((int8_t)c->shiftDown!=0){                  /* reverse button held */
            if (c->gear==-1) return;
            if (lowSpeed(c)>speed){c->gear=0;vehicleSetGear(c,-1);}
            if (c->gear==-1) return;
            c->throttle=0.0f;                          /* still rolling: cut the throttle */
        } else if (c->gear==-1){c->gear=0;vehicleSetGear(c,1);}   /* released: reverse -> first */
        return;
    }
    if (c->shiftDown==1){
        if (c->gear==0 && lowSpeed(c)>speed) vehicleSetGear(c,-1);   /* neutral, nearly stopped: reverse */
        else if (c->gear>0) vehicleSetGear(c,c->gear-1);
    }
    if (c->shiftUp==1 && !(c->gear>=c->topGear)) vehicleSetGear(c,c->gear+1);
}
void vehicleAutoShift(VehicleGearbox *c,float arg)
{
    if ((int8_t)c->shiftDown!=0) return;
    float speed=vehicleHorizontalSpeed(c);
    if (lowSpeed(c)>speed){
        if (c->brake==1.0f){c->gear=0;c->targetGear=0;}
        else {c->gear=1;c->targetGear=1;}
        return;
    }
    int g=c->gear;
    const int maxGear=(int)(sizeof c->ratio/sizeof c->ratio[0])-2;
    if (g<=0 || g>maxGear || c->shiftTimer!=0) return;
    const float currentRatio=c->ratio[g+1];
    /* A manual shift can select a zero-ratio slot before the driver switches to automatic. */
    if (currentRatio==0.0f) return;
    float cur=arg/currentRatio;                        /* wheel speed recovered from geared rpm */
    float lowerRpm=cur*c->ratio[g];                    /* same wheel speed in the next lower gear */
    float here=vehicleDriveTorque(&c->engine,arg);
    float lower=vehicleDriveTorque(&c->engine,lowerRpm);
    here=here*currentRatio;lower=lower*c->ratio[g];
    if (g>1 && lower>here){
        float d=lower-here;
        if (d>VEHICLE_DOWNSHIFT_MARGIN){vehicleSetGear(c,g-1);c->shiftTimer=c->shiftLength;}
        return;
    }
    if (g>=c->topGear || g==maxGear) return;
    const float upperRatio=c->ratio[g+2];
    const float upper=vehicleDriveTorque(&c->engine,cur*upperRatio)*upperRatio;
    if (upper>here){
        float d=upper-here;
        if (d>VEHICLE_UPSHIFT_MARGIN) vehicleSetGear(c,g+1);
    }
}
