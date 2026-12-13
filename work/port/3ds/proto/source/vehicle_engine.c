#include "vehicle_engine.h"
#include <math.h>
/* 0x8c02bfcc: sqrt of the 4-lane inner product (fourth lane zero), accumulated lane by lane. */
static float length3(const float v[3])
{
    volatile float a=v[0]*v[0],b=v[1]*v[1],c=v[2]*v[2];
    float sum=0.0f;sum=sum+a;sum=sum+b;sum=sum+c;sum=sum+0.0f;
    return sqrtf(sum);
}
float vehicleSteerLoad(const VehicleEngine *car)
{
    float st=car->steer*4.0f;
    float v=length3(car->displacement);
    if (0.0f>v) v=-v;
    if (0.0f>st) st=-st;
    if (st>1.0f) st=1.0f;
    const float limit=1.5f,k=0.0f;
    if (v>limit) return 1.0f;
    st=st*v;st=st/limit;
    float r=1.0f-st;r=k*r;
    return 1.0f-r;
}
float vehicleDriveTorque(const VehicleEngine *car,float rpm)
{
    float s=car->torqueScale;
    s=s*vehicleSteerLoad(car);
    s=s*car->driverScale;
    if (1000.0f>rpm) rpm=1000.0f;
    float x=rpm/car->revRange;
    if (0.0f>x) x=0.0f;
    if (x>1.0f) return 0.0f;
    float t10=x*10.0f;
    int i=(int)t10;
    float t0=car->curve[i],t1=car->curve[i+1];
    float dT=t1-t0;
    float fi=(float)i;fi=fi/10.0f;
    float fx=x-fi;fx=fx*dT;fx=fx/0.1f;
    float interp=fx+t0;
    return interp*s;
}
float vehicleBrakeTorque(const VehicleEngine *car,float rpm)
{
    float k=car->torqueScale*car->driverScale;
    float x=rpm/car->revRange;
    x=x-0.1f;x=x*10.0f;
    if (0.0f>x) x=0.0f; else if (x>1.0f) x=1.0f;
    float t=1.0f*x;t=t*k;
    return -t;
}
float vehicleNetTorque(const VehicleEngine *car,float rpm,float throttle,float sign)
{
    float drive=vehicleDriveTorque(car,rpm);
    float brake=vehicleBrakeTorque(car,rpm);
    float b=brake;
    if (sign>0.0f) b=-brake;
    drive=drive-b;
    volatile float prod=throttle*drive;
    return b+prod;
}
