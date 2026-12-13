#include "vehicle_drivetrain.h"
#include "vehicle_drive.h"
#include <math.h>
/* Port of 0x8c0dfd90 (engine / drivetrain / gear state), see vehicle_drivetrain.h. The comments name the original
 * addresses of the literals so the constants can be traced. Evaluation order follows the disassembly. */
#define VD_DEADZONE 0.01f             /* 0x8c10760c */
#define VD_INPUT_BASE 5.0f            /* 0x8c107610 */
#define VD_INPUT_SLOPE 10.0f          /* 0x8c107614 */
#define VD_ACCUM_STEP 0.5f            /* 0x8c107608 */
#define VD_TWO_PI 6.2831855f          /* 0x8c0dffe0 */
#define VD_SECONDS 60.0f              /* 0x8c0dffe8 */
#define VD_COUPLED_TARGET 0.75f       /* 0x8c1075ec */
#define VD_RPM_RATE 0.05f             /* 0x8c1075d8 */
#define VD_ACCUM_MIN_X 0.001f         /* 0x8c0e0154 */
#define VD_IDLE_RPM 800.0f            /* 0x8c0e015c */
#define VD_OVERREV_TORQUE 4.0f        /* 0x8c0e0280 */
#define VD_STANDSTILL_SQ 0.001f       /* 0x8c0e0288 */
#define VD_STANDSTILL_THROTTLE 0.01f  /* 0x8c0e0290 */
#define VD_OVERSPEED_MARGIN 300.0f    /* 0x8c107600 */
#define VD_LAUNCH_THRESHOLD 0.1f      /* 0x8c0e0468 */
#define VD_COEF_CAP 0.1f              /* 0x8c1191e4 */
#define VD_LAUNCH_HIGH 2.5f           /* 0x8c0f7460, used when the driver float is above 1.0 */
#define VD_LAUNCH_LOW 0.99f           /* 0x8c0f7464 */
#define VD_GRAVITY (-9.81f)           /* literal 0xc11cf5c3 at 0x8c0e0544 */
#define VD_FADE_SPEED 1.0f            /* 0x8c1191e0 */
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
void vehicleDrivetrainStep(VehicleDrivetrain *car,VehicleEngineState *table,int flag,float input)
{
    VehicleGearbox *gb=&car->gearbox;
    VehicleEngineState *E=table;
    float thr=gb->throttle;                      /* sp[0]: pedal A at entry, used for the whole call */
    float rpm=car->engineRpm;                    /* fr13 */
    float wavg=0.0f;                             /* fr14 */
    float a=input;                               /* fr15 */
    float lat=dot3(car->right,gb->engine.displacement);
    float fwd=dot3(gb->forward,gb->engine.displacement);
    float s2=fwd*fwd;s2=fmac(s2,lat,lat);
    /* 0x8c099afc(table,0,40) and car+0x58 = 0 */
    E->circumference=E->radius=E->diameter=E->speed=E->revPerTick=E->roadRpm=E->torque=E->groundRpm=E->ratio=E->driveForce=0.0f;
    car->tractionCoef=0.0f;
    /* dead-zone toward zero, scale by 5+10*launchInput, absolute value, clamp to 1 */
    if (0.0f>a) {a=a+VD_DEADZONE;if (a>0.0f) a=0.0f;}
    else {a=a-VD_DEADZONE;if (0.0f>a) a=0.0f;}
    {float k=fmac(VD_INPUT_BASE,car->launchInput,VD_INPUT_SLOPE);a=a*k;}
    if (0.0f>a) a=-a;
    if (a>1.0f) a=1.0f;
    /* gear shift state machine (the only place that moves gear toward targetGear) */
    if (gb->shiftTimer!=0) {
        if (gb->targetGear==gb->gear) gb->shiftTimer=gb->shiftTimer-1;
        else if (gb->shiftLength==gb->shiftTimer) gb->gear=gb->targetGear;
        else gb->shiftTimer=gb->shiftTimer+1;
    }
    /* mean spin of the driven wheels: 4 unrolled iterations of 0x8c0ac256 + add */
    VehicleDrive drive;
    drive.gear=gb->gear;drive.drivetrain=car->drivetrain;drive.launchGain=car->launchState;drive.damperScale=0.0f;drive.springScale=0.0f;
    for (int i=0;i<3;i++) {drive.forwardAxis[i]=gb->forward[i];drive.displacement[i]=gb->engine.displacement[i];}
    int n=0;
    for (int i=0;i<4;i++) if (vehicleWheelDriven(&drive,i)) {n++;wavg=wavg+car->wheelSpin[i];}
    E->radius=car->wheelRadius;
    {float two=1.0f;two=two+1.0f;E->diameter=E->radius*two;}
    E->circumference=E->radius*VD_TWO_PI;
    wavg=wavg/(float)n;                          /* n == 0 gives 0/0 = NaN, unreachable (every drivetrain value drives >= 2 wheels) */
    E->speed=sqrtf(s2);
    E->revPerTick=E->speed/E->circumference;
    E->roadRpm=(E->revPerTick*gb->tickRate)*VD_SECONDS;
    E->ratio=vehicleGearRatio(gb,gb->gear+1);
    E->groundRpm=E->roadRpm*E->ratio;            /* also the global 0x8c5b82c8 read by 0x8c0aae18 */
    /* clutch / launch factor from the verified drive-factor port */
    drive.gear=gb->gear;
    float sp4=vehicleDriveFactor(&drive,E->groundRpm,rpm,wavg,lat,s2,thr);
    sp4=fmac(sp4,thr,a);
    if (sp4>1.0f) sp4=1.0f;
    if (flag==0) sp4=1.0f;
    float x=thr*sp4;
    float q=1.0f-x;q=q*q;q=q*q;                  /* (1-x)^4 */
    int coupled=(gb->gear!=0) && (car->clutchButton==0);
    if (coupled) rpm=rpm+vehicleSlipLimit(E->groundRpm,rpm,q);
    float target=fmac(E->groundRpm,thr,gb->engine.revRange-E->groundRpm);
    if (coupled && flag!=0) target=target*VD_COUPLED_TARGET;
    float d=target-rpm;d=d*VD_RPM_RATE;
    d=d*(coupled?sp4:1.0f);
    rpm=rpm+d;
    if (x>VD_ACCUM_MIN_X && gb->gear!=0 && flag!=0 && (car->clutchButton==0 || car->drivetrain==1)) {
        for (int i=0;i<4;i++) if (vehicleWheelDriven(&drive,i)) {
            car->wheel[i].accumA=fmac(car->wheel[i].accumA,x,VD_ACCUM_STEP);
            car->wheel[i].accumB=car->wheel[i].accumB+x;
        }
    }
    if (VD_IDLE_RPM>rpm) rpm=VD_IDLE_RPM;
    if (rpm>gb->engine.revRange) rpm=gb->engine.revRange;
    car->engineRpm=rpm;car->engineRpmOut=rpm;
    float wsig=(gb->gear>=0)?wavg:-wavg;
    E->torque=vehicleNetTorque(&gb->engine,car->engineRpm,thr,wsig)*1.0f;     /* 0x8c1075c0 = 1.0 */
    if (E->groundRpm>gb->engine.revRange) {      /* over-rev: engine braking */
        E->torque=gb->engine.torqueScale*VD_OVERREV_TORQUE;E->torque=-E->torque;
        if (wavg>0.0f) E->torque=-E->torque;
        if (gb->gear<0) E->torque=-E->torque;
    }
    {float f2=dot3(gb->forward,gb->engine.displacement);f2=f2*f2;
     if (VD_STANDSTILL_SQ>f2 && 0.0f>E->torque && VD_STANDSTILL_THROTTLE>thr) E->torque=0.0f;}
    E->driveForce=(E->torque*E->ratio)/E->radius;
    {float force=E->driveForce;
     if (E->groundRpm-VD_OVERSPEED_MARGIN>rpm && ((0.0f>wavg && gb->gear>0) || (wavg>0.0f && gb->gear<0)) && force>0.0f) {
         force=force*1.0f;E->driveForce=-force;}}   /* 0x8c1075dc = 1.0 */
    car->groundRpm=E->groundRpm;
    if (gb->autoFlag!=0) vehicleAutoShift(gb,E->groundRpm);                   /* 0x8c0aab34 */
    vehicleGearControl(gb);                                                    /* 0x8c0aaa24 */
    drive.gear=gb->gear;
    float eng=(car->engineRpmOut>VD_IDLE_RPM && gb->gear!=0)?1.0f:0.0f;
    float we;
    if (E->ratio==0.0f) we=0.0f;
    else {float t0=car->engineRpmOut*VD_TWO_PI;t0=t0/E->ratio;float den=gb->tickRate*VD_SECONDS;we=t0/den;}
    for (int i=0;i<4;i++) if (vehicleWheelDriven(&drive,i)) {
        float w=car->wheel[i].spin;float dw=we-w;
        car->wheel[i].spin=fmac(w,eng,dw);
    }
    float tick2=gb->tickRate*gb->tickRate;
    float acc=(E->driveForce*1.0f)/tick2;        /* 0x8c1075e0 = 1.0 */
    if (gb->gear>=0) {if (gb->gear>0) acc=-acc; else acc=0.0f;}
    car->driveAccel=acc;
    if (sp4>VD_LAUNCH_THRESHOLD && car->launchState>0.0f) car->launchState=1.0f;
    float u=car->launchState;
    float om=-u;om=om+1.0f;
    float L=fmac(u,om,car->launchBase);
    sp4=sp4*L;
    car->tractionCoef=(sp4*thr)*car->tractionMul;
    if (car->carType==0 && car->tractionCoef>VD_COEF_CAP) car->tractionCoef=VD_COEF_CAP;
    if (gb->gear>1) car->tractionCoef=0.0f;
    if (gb->gear>=1) {                           /* first-gear launch assist, driver float is the 0x8c1a2ae4 row +0x44 */
        float m=gb->engine.driverScale;
        float c=(m>1.0f)?VD_LAUNCH_HIGH:VD_LAUNCH_LOW;
        float mm=m+(-1.0f);
        float g1=fmac(1.0f,c,mm);
        float g=VD_GRAVITY/tick2;
        float t=car->field28c*g;t=t*car->field160;t=t*g1;t=t*car->launchMul;t=t*sp4;t=t*thr;
        car->driveAccel=fmac(car->driveAccel,om,t);
    }
    if (car->driveAccel>0.0f && gb->gear>0) {    /* fade a positive (braking) acceleration at low wheel speed */
        float s=wavg;if (0.0f>wavg) s=-s;
        if (VD_FADE_SPEED>s) {s=s/VD_FADE_SPEED;car->driveAccel=car->driveAccel*s;}
    }
}
