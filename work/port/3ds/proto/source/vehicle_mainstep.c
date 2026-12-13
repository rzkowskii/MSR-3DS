#include "vehicle_mainstep.h"
#include "vehicle_orient.h"
#include <math.h>
#include <string.h>
/* Port of 0x8c0ab7b8 (main handling step) and 0x8c03c14e (physics entry), see vehicle_mainstep.h.
 * Every float operation is one SH-4 instruction: a multiply feeding an FMAC is rounded before the add, so the compiler must
 * never fuse them. Evaluation order follows the disassembly. Comments name the original addresses of the literals. */
#if defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#elif defined(__GNUC__)
#pragma GCC optimize("fp-contract=off")
#endif

/* ---------------------------------------------------------------- native field access */
static float rdf(const uint8_t *p,int o){float v;memcpy(&v,p+o,4);return v;}
static void wrf(uint8_t *p,int o,float v){memcpy(p+o,&v,4);}
static int32_t rdi(const uint8_t *p,int o){int32_t v;memcpy(&v,p+o,4);return v;}
static void wri(uint8_t *p,int o,int32_t v){memcpy(p+o,&v,4);}
static uint32_t rdu(const uint8_t *p,int o){uint32_t v;memcpy(&v,p+o,4);return v;}
static float constf(uint32_t b){float f;memcpy(&f,&b,4);return f;}

#define K_RATE_NUM   constf(0x44c9299au)   /* 1609.3, literal 0x8c0aba48 */
#define K_SECONDS    constf(0x45610000u)   /* 3600.0, literal 0x8c0aba44 */
#define K_PEDAL_IDLE constf(0x3dcccccdu)   /* 0.1, literal 0x8c0aba4c */
#define K_TIMER_STEP constf(0x3d4ccccdu)   /* 0.05, literal 0x8c0abb70 */
#define K_TIMER_DECAY constf(0x3c888889u)  /* 1/60, literal 0x8c0abb74 */
#define K_SLIP_EPS   constf(0x38d1b717u)   /* 1e-4, literal 0x8c0abb88 */
#define K_STEER_EPS  constf(0x3727c5acu)   /* 1e-5, literal 0x8c0abd2c */
#define K_QUARTER    constf(0x3e800000u)   /* 0.25, literal 0x8c0abd20 */
#define K_TARGET_DEAD constf(0x38d1b717u)  /* 1e-4, literals 0x8c0abda8 (negated) and 0x8c0abdac */
#define K_GRAVITY    constf(0xc11cf5c3u)   /* -9.81, literal 0x8c0abf3c */
#define K_SQUAT_GATE constf(0x358637bdu)   /* 1e-6, literal 0x8c0ac080 */
#define K_OMEGA_GATE constf(0x3a83126fu)   /* 0.001, literal 0x8c0ac1ec */

void vehicleMainDefaultTuning(VehicleMainTuning *t)
{
#define VEHICLE_MAIN_SET_f(n,d) t->n=constf(d);
#define VEHICLE_MAIN_SET_i(n,d) t->n=(int32_t)(d);
#define X(k,n,a,d) VEHICLE_MAIN_SET_##k(n,d)
    VEHICLE_MAIN_TUNING_FIELDS(X)
#undef X
}

/* SH-4 FMAC: the product is rounded, then added (the oracle does not fuse). */
static float fmac(float acc,float a,float b){volatile float p=a*b;return acc+p;}
/* 0x8c02bfb6 FIPR of two vec3 with lane 3 zero: products rounded, summed lane by lane from 0 (the oracle's exact IEEE FIPR). */
static float dot3(const float a[3],const float b[3])
{
    volatile float p0=a[0]*b[0],p1=a[1]*b[1],p2=a[2]*b[2],p3=0.0f*0.0f;
    float sum=0.0f;sum=sum+p0;sum=sum+p1;sum=sum+p2;sum=sum+p3;
    return sum;
}
/* 0x8c0974a4: out = a + s*b */
static void madd(float out[3],const float a[3],const float b[3],float s)
{
    for (int i=0;i<3;i++){volatile float t=s*b[i];out[i]=a[i]+t;}
}
/* 0x8c0974f0: out = a - b */
static void sub3(float out[3],const float a[3],const float b[3]){for (int i=0;i<3;i++) out[i]=a[i]-b[i];}
/* 0x8c0ac62c: out = (a + b) * 0.5 */
static void mid3(float out[3],const float a[3],const float b[3]){for (int i=0;i<3;i++){float s=a[i]+b[i];out[i]=s*0.5f;}}
/* 0x8c097690: out = row3 + v0*row0 + v1*row1 + v2*row2 (component by component, rounded products) */
static void xform(float out[3],const float m[16],const float v[3])
{
    for (int c=0;c<3;c++) {
        float o=m[12+c];
        for (int k=0;k<3;k++) {volatile float t=v[k]*m[4*k+c];o=o+t;}
        out[c]=o;
    }
}
/* 0x8c02bfdc: out = in * (1/|in|); returns |in| (a zero vector gives NaN like the original) */
static float normalise3(float out[3],const float in[3])
{
    float len=sqrtf(dot3(in,in));
    float inv=1.0f/len;
    for (int i=0;i<3;i++){volatile float t=in[i]*inv;out[i]=t;}
    return len;
}
/* dead zone: pulls v toward 0 by d, never across it */
static float deadzone(float v,float d)
{
    if (0.0f>v) {v=v+d;if (v>0.0f) v=0.0f;}
    else {v=v-d;if (0.0f>v) v=0.0f;}
    return v;
}
/* 0x8c0ac256: is wheel k driven (drivetrain 1: front pair, 2: rear pair, else all) */
static int wheelDriven(int32_t mode,int k)
{
    if (mode==1) return k<2;
    if (mode==2) return k>=2;
    return 1;
}

/* ---------------------------------------------------------------- drivetrain marshalling (0x8c0dfd90) */
static void loadDrivetrain(VehicleDrivetrain *d,const uint8_t *car,const VehicleMainWorld *W,float R)
{
    VehicleGearbox *g=&d->gearbox;
    g->engine.torqueScale=rdf(car,0x21c);g->engine.revRange=rdf(car,0x220);
    for (int i=0;i<12;i++) g->engine.curve[i]=rdf(car,0x24c+4*i);
    g->engine.driverScale=W->driverScale;g->engine.steer=rdf(car,0x320);
    for (int i=0;i<3;i++) {g->engine.displacement[i]=rdf(car,0x40+4*i);g->forward[i]=rdf(car,0x20+4*i);d->right[i]=rdf(car,4*i);}
    g->topGear=rdi(car,0x214);g->shiftLength=rdi(car,0x218);
    for (int i=0;i<8;i++) g->ratio[i]=rdf(car,0x22c+4*i);
    g->autoFlag=rdi(car,0x2e0);g->gear=rdi(car,0x314);g->targetGear=rdi(car,0x318);g->shiftTimer=rdi(car,0x31c);
    g->throttle=rdf(car,0x324);g->brake=rdf(car,0x328);g->shiftUp=car[0x32d];g->shiftDown=car[0x32e];g->tickRate=R;
    d->wheelRadius=rdf(car,0x188);d->field160=rdf(car,0x160);d->field28c=rdf(car,0x28c);d->launchBase=rdf(car,0x2a8);
    d->launchMul=rdf(car,0x2ac);d->tractionMul=rdf(car,0x2b4);
    for (int i=0;i<4;i++) d->wheelSpin[i]=rdf(car,0x2f4+4*i);
    d->tractionCoef=rdf(car,0x58);d->engineRpmOut=rdf(car,0x304);d->engineRpm=rdf(car,0x308);d->groundRpm=rdf(car,0x30c);
    d->driveAccel=rdf(car,0x310);d->clutchButton=car[0x32c];d->drivetrain=rdi(car,0x3dc);d->launchState=rdf(car,0x3f4);
    d->launchInput=rdf(car,0x3f8);d->carType=rdi(car,0x418);
    for (int i=0;i<4;i++) {
        const uint8_t *w=car+0x5c+0x6c*i;
        d->wheel[i].spin=rdf(w,0x24);d->wheel[i].accumA=rdf(w,0x4c);d->wheel[i].accumB=rdf(w,0x50);
    }
}
/* Only the fields the driver writes go back into the record. */
static void storeDrivetrain(uint8_t *car,const VehicleDrivetrain *d)
{
    const VehicleGearbox *g=&d->gearbox;
    wrf(car,0x58,d->tractionCoef);wrf(car,0x304,d->engineRpmOut);wrf(car,0x308,d->engineRpm);wrf(car,0x30c,d->groundRpm);
    wrf(car,0x310,d->driveAccel);wrf(car,0x3f4,d->launchState);
    wri(car,0x314,g->gear);wri(car,0x318,g->targetGear);wri(car,0x31c,g->shiftTimer);wrf(car,0x324,g->throttle);
    for (int i=0;i<4;i++) {
        uint8_t *w=car+0x5c+0x6c*i;
        wrf(w,0x24,d->wheel[i].spin);wrf(w,0x4c,d->wheel[i].accumA);wrf(w,0x50,d->wheel[i].accumB);
    }
}

/* ---------------------------------------------------------------- 0x8c0ab7b8 */
int vehicleMainStep(uint8_t *car,const VehicleMainWorld *W,VehicleMainGlobals *Gl)
{
    VehicleMainTuning tdef;const VehicleMainTuning *T=W->tune;
    if (!T) {vehicleMainDefaultTuning(&tdef);T=&tdef;}
    VehicleTyreTuning ydef;const VehicleTyreTuning *Y=W->tyreTune;
    if (!Y) {
        vehicleTyreDefaultTuning(&ydef);
        /* The game image holds 0x3f6147ae at 0x8c1076c8 (gripTable[3]); vehicle_tyre.c's default has 0x3f60a3d7 (its check seeded
         * its own table, so the difference was never compared). Corrected here without editing vehicle_tyre.c. */
        ydef.gripTable[3]=constf(0x3f6147aeu);
        Y=&ydef;
    }
    const float R=W->tickRate;
    uint8_t P[0x50];memset(P,0,sizeof P);              /* the out frame (sp+0x94): the tyre model accumulates into it */
    float V[3];

    /* 0. AI cars default to a rear driven drivetrain */
    if (T->aiRearDrive!=0 && rdi(car,0x418)==0 && rdi(car,0x3dc)==0) wri(car,0x3dc,2);

    /* 1. rubber band power scale and brake gain */
    Gl->loadScale=1.0f;
    float s=W->driverScale;
    float p;
    {
        float K=(s>1.0f)?constf(0x40200000u):constf(0x3f7d70a4u);   /* 2.5 at 0x8c0f7460, 0.99 at 0x8c0f7464 */
        float t=s+(-1.0f);
        p=fmac(1.0f,K,t);
    }
    float brakeGain;
    {
        float k=Y->rearLoadK*Y->rearLoadHalf;               /* 0x8c0f7454 * 0x8c0f7458 = 0.35 */
        brakeGain=fmac(1.0f,rdf(car,0x328),k);
    }
    wri(P,0x48,0);wri(P,0x4c,1);wrf(P,0x44,0.0f);wrf(P,0x2c,0.0f);

    /* 2. snapshots and the position history */
    memcpy(car+0x360,car,0x40);
    memcpy(car+0x3a0,car+0x40,12);
    Gl->history[0]=Gl->history[3];Gl->history[1]=Gl->history[4];Gl->history[2]=Gl->history[5];
    Gl->history[3]=Gl->history[6];Gl->history[4]=Gl->history[7];Gl->history[5]=Gl->history[8];
    Gl->history[6]=rdu(car,0x30);Gl->history[7]=rdu(car,0x34);Gl->history[8]=rdu(car,0x38);
    float M[16];memcpy(M,car,sizeof M);
    memcpy(V,car+0x40,12);
    float vl=dot3(M,V);
    float vf=dot3(M+8,V);
    float speed;
    {
        float t=vf*vf;t=fmac(t,vl,vl);speed=sqrtf(t);
    }
    int32_t dmode=rdi(car,0x3dc);
    float axleShare;
    if (wheelDriven(dmode,0) && wheelDriven(dmode,2)) {axleShare=0.5f;wrf(car,0x58,0.0f);}
    else axleShare=wheelDriven(dmode,0)?1.0f:0.0f;

    /* 3. standstill timers */
    {
        float thr=((K_RATE_NUM/(R*K_SECONDS))/R)*(1.0f+1.0f);
        if (thr>speed && K_PEDAL_IDLE>rdf(car,0x324)) {wrf(car,0x3f4,1.0f);wrf(car,0x3f8,0.0f);}
        else {
            float t=rdf(car,0x3f4)-K_TIMER_STEP;
            wrf(car,0x3f4,(0.0f>t)?0.0f:t);
        }
        if (rdf(car,0x3f8)>1.0f) wrf(car,0x3f8,1.0f);
        float u=rdf(car,0x3f8)-K_TIMER_DECAY;
        wrf(car,0x3f8,(0.0f>u)?0.0f:u);
    }

    /* 4. slip angle of the rear axle: previous rear hub midpoint -> the car origin */
    float sinA,s12,s13;
    {
        float rear[3],loc[3],anc[3],d[3],h2[3],h3[3];
        memcpy(h2,car+0x5c+0xd8+0x38,12);memcpy(h3,car+0x5c+0x144+0x38,12);
        mid3(rear,h2,h3);
        loc[0]=0.0f;loc[1]=0.0f;loc[2]=rdf(car,0x3c0)*T->ctAnchorZ;
        xform(anc,M,loc);
        sub3(d,anc,rear);
        float x=dot3(M,d),z=dot3(M+8,d);
        float t=z*z;t=fmac(t,x,x);t=t+K_SLIP_EPS;
        float len=sqrtf(t);
        sinA=x/len;
        s12=deadzone(sinA,T->ctCounterDead)*T->ctCounterScale;
        s13=deadzone(sinA,T->ctSlipDead);
        s13=s13*T->ctSlipScale;
        if (-T->ctOne>s13) s13=-T->ctOne;
        if (s13>T->ctOne) s13=T->ctOne;
    }

    /* 5. AI grip multiplier */
    float RB;
    if (rdi(car,0x418)==0) {
        float X=fmac(T->aiGripBase,rdf(car,0x328),T->aiGripPedal);
        Gl->stubCounter++;                              /* 0x8c0aeaa2: counts the call, returns 0.0 */
        float g=0.0f;
        float Yv=(-g)+1.0f;
        RB=fmac(1.0f,Yv,X);
    } else RB=1.0f;
    Gl->loadScale=RB;

    /* 6. speed sensitive steering */
    if (T->ctFlags!=0) {
        float vfAbs=dot3(M+8,V);
        if (0.0f>vfAbs) vfAbs=-vfAbs;
        float acc=0.0f;
        for (int i=0;i<4;i++) acc=fmac(acc,p,rdf(car,0x5c+0x6c*i+0x2c));
        float S4=acc*K_QUARTER;S4=S4*RB;
        float num=T->ctSteerGrip*(rdf(car,0x3bc)-rdf(car,0x3c0));num=num*S4;
        float h=vehicleExpf(T->ctSpeedExp*vehicleLogf(vfAbs));
        float L=num/(h+K_STEER_EPS);
        if (0.0f>L) L=-L;
        L=L*brakeGain;
        float capv=s12;
        if (0.0f>capv) capv=-capv;
        if (capv>T->ctCounterCap) capv=T->ctCounterCap;
        if (T->steerSignFlag!=0) s12=-s12;
        int32_t fl=T->ctFlags;
        if (fl&1) {
            if (capv>L) {
                float t=rdf(car,0x320)*s12;
                if (t>0.0f) L=capv;
            }
        }
        float lim=rdf(car,0x2cc);
        if (L>lim) L=lim;
        else {float nl=-lim;if (nl>L) L=-lim;}
        float st=rdf(car,0x320);
        float st2=st*st;
        if (fl&2) {if (st>0.0f) st=st*st;else st=-st2;}
        else if (fl&4) st=st*st2;
        if (fl&8) L=1.0f;
        float tgt=st*L;
        float cur=rdf(car,0x78);
        float ng=-tgt;
        if (-K_TARGET_DEAD>ng) {cur=cur-rdf(car,0x2d0);if (ng>cur) cur=ng;}
        else if (ng>K_TARGET_DEAD) {cur=cur+rdf(car,0x2d0);if (cur>ng) cur=ng;}
        else cur=cur*T->steerDecay;
        wrf(car,0xe4,cur);wrf(car,0x78,cur);
    }
    if (car[0x333]!=0) {float st=rdf(car,0x320);wrf(car,0xe4,st);wrf(car,0x78,st);car[0x333]=0;}

    /* 7. axle grip limits, the four wheel force models, the drivetrain */
    float mass=rdf(car,0x28c);
    {
        float gm=K_GRAVITY/(R*R);
        float front=mass*gm;front=front*rdf(car,0x5c+0x2c);front=front*p;front=front*RB;
        wrf(P,0x30,-front);
        float gm2=K_GRAVITY/(R*R);
        float rear=mass*gm2;rear=rear*rdf(car,0x5c+0xd8+0x2c);rear=rear*p;rear=rear*RB;
        wrf(P,0x34,-rear);
    }
    wrf(P,0x38,s13);wrf(P,0x3c,speed);wrf(P,0x40,brakeGain);wrf(P,0x44,axleShare);
    for (int i=0;i<4;i++) {
        VehicleTyreWorld tw;
        tw.tickRate=R;tw.loadScale=Gl->loadScale;tw.trackLoaded=W->trackLoaded;tw.gripCondition=W->gripCondition;
        tw.ground=&W->ground[i];tw.tune=Y;
        vehicleTyreWheel(P,car,i,&tw);
    }
    {
        VehicleDrivetrain dt;
        loadDrivetrain(&dt,car,W,R);
        vehicleDrivetrainStep(&dt,&Gl->table,rdi(P,0x4c),sinA);
        storeDrivetrain(car,&dt);
    }

    /* 8. linear integration */
    float F[3],torque[3];
    memcpy(torque,P+0x14,12);memcpy(F,P+0x20,12);
    {
        float gm=K_GRAVITY/(R*R);
        F[1]=fmac(F[1],gm,mass);
    }
    {
        float inv=1.0f/mass;
        madd(V,V,F,inv);
    }
    if (rdi(car,0x314)==0) for (int i=0;i<3;i++) V[i]=V[i]*T->dampLow;
    {
        float vh[3];
        float vlen=normalise3(vh,V);
        float c=dot3(vh,M);
        c=c*c;
        float k=(T->lateralDragK*c)*vlen;
        madd(V,V,vh,-k);
    }
    {
        float vx2=V[0]*V[0],vz2=V[2]*V[2];
        if (rdi(car,0x314)>=1 && car[0x32c]==0 && rdf(car,0x328)==0.0f) {
            float q=vz2*vz2;q=fmac(q,vx2,vx2);
            if (q>K_SQUAT_GATE) {
                float t=rdf(car,0x324)*rdf(car,0x58);
                torque[0]=fmac(torque[0],T->squatTorque,t);
            }
        }
    }
    torque[0]=torque[0]/T->torqueDivX;
    torque[2]=torque[2]/T->torqueDivZ;
    torque[1]=torque[1]/T->torqueDivY;
    memcpy(car+0x40,V,12);

    /* 9. angular integration */
    float dwy;
    {
        float om0=rdf(car,0x4c),om2=rdf(car,0x54);
        if (rdi(P,0x48)==0) {
            float t=torque[0]/(mass*rdf(car,0x3ac));
            om0=fmac(om0,T->pitchGain,t);
            dwy=torque[1]/(mass*rdf(car,0x3b0));
            om2=om2+torque[2]/(mass*rdf(car,0x3b4));
        } else dwy=torque[1]/(mass*rdf(car,0x3b0));
        wrf(car,0x4c,om0);wrf(car,0x54,om2);
    }
    {
        float sp3=sqrtf(dot3(V,V));
        float a=T->ctYawA,b=T->ctYawB;
        float lim=fmac(a,sp3*(1.0f+1.0f),b-a);
        if (dwy>lim) dwy=lim;
        else {float nl=-lim;if (nl>dwy) dwy=nl;}
        wrf(car,0x50,rdf(car,0x50)+dwy);
    }
    vehicleLowSpeedHold((VehicleOrient *)car,W->startWord);
    {
        float om[3];memcpy(om,car+0x4c,12);
        if (K_OMEGA_GATE>dot3(om,om)) {
            float k=-(speed/T->restSpeed)+1.0f;
            if (0.0f>k) k=0.0f;
            k=-(k*T->restFade)+1.0f;
            for (int i=0;i<3;i++) om[i]=om[i]*k;
        }
        float lim=T->pitchClamp;
        if (om[0]>lim) om[0]=lim;
        {float nl=-lim;if (nl>om[0]) om[0]=nl;}
        memcpy(car+0x4c,om,12);
    }
    vehicleIntegrateOrientation((VehicleOrient *)car);
    {
        float pos[3];memcpy(pos,car+0x30,12);
        memcpy(V,car+0x40,12);                          /* the hold may have zeroed vx and vz */
        madd(pos,pos,V,1.0f);
        memcpy(car+0x30,pos,12);
    }
    if (rdi(P,0x48)==0) vehicleGroundFollow((VehicleGroundCar *)car,R,W->terrain,W->terrainCtx);

    /* 10. tail: mean ground colour, timers, previous pedal A */
    {
        const uint8_t *a=P,*b=P+4,*c=P+8,*d=P+12;
        uint8_t o[4];
        o[2]=(uint8_t)(((uint32_t)a[2]+b[2]+c[2]+d[2])>>2);
        o[1]=(uint8_t)(((uint32_t)a[1]+b[1]+c[1]+d[1])>>2);
        o[0]=(uint8_t)(((uint32_t)a[0]+b[0]+c[0]+d[0])>>2);
        o[3]=0xff;
        memcpy(car+0x3d0,o,4);
    }
    {
        float t=rdf(car,0x400)-T->decay400;
        wrf(car,0x400,t);
        if (0.0f>t) wrf(car,0x400,0.0f);
    }
    memcpy(car+0x3fc,car+0x324,4);
    Gl->clearWord=0;
    return rdi(P,0x48);
}

/* ---------------------------------------------------------------- 0x8c03c14e */
typedef struct {
    const VehicleMainWorld *world;
    VehicleMainGlobals *globals;
    const VehiclePhysicsCallbacks *callbacks;
    int result;
} PhysicsCtx;
static void hookMain(void *car,void *ctx)
{
    PhysicsCtx *c=(PhysicsCtx *)ctx;
    c->result=vehicleMainStep((uint8_t *)car,c->world,c->globals);
}
static void hookWall(void *car,void *car2,const float prev[16],void *ctx)
{
    PhysicsCtx *c=(PhysicsCtx *)ctx;
    if (c->callbacks && c->callbacks->wallStep) c->callbacks->wallStep(car,car2,prev,c->callbacks->ctx);
}
static void hookDebug(void *car,const void *table,void *ctx)
{
    PhysicsCtx *c=(PhysicsCtx *)ctx;
    if (c->callbacks && c->callbacks->debugFill) c->callbacks->debugFill(car,table,c->callbacks->ctx);
}
int vehiclePhysicsStep(uint8_t *car,int32_t debugFlag,const void *debugTable,const VehicleMainWorld *world,VehicleMainGlobals *globals,
                       const VehiclePhysicsCallbacks *callbacks)
{
    PhysicsCtx c;c.world=world;c.globals=globals;c.callbacks=callbacks;c.result=0;
    VehiclePhysicsHooks h;h.mainStep=hookMain;h.wallStep=hookWall;h.debugFill=hookDebug;
    vehiclePhysicsEntry((VehicleGroundCar *)car,debugFlag,debugTable,&h,&c);
    return c.result;
}
