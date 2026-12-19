#include "vehicle_sim.h"
#include "vehicle_groundcolour.h"
#include "vehicle_orient.h"
#include "vehicle_groundfollow.h"
#include <math.h>
#include "portmath.h"
#include <stdlib.h>
#include <string.h>
/* Player car simulation: glue between the oracle-verified vehicle_*.c ports, the 3DS collision grid and the ported body driver.
 * Everything in here that is NOT a verified port is marked UNVERIFIED with the original address it stands for. */
#if defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#elif defined(__GNUC__)
#pragma GCC optimize("fp-contract=off")
#endif

/* Sign between the Race.yaw convention (positive steer increases yaw) and car+0x320. Measured with the ported handling:
 * positive car steer makes the yaw rate (+0x50) negative, i.e. decreases Race.yaw (see qa/VEHICLE-SIM.md, decision c). */
#define STEER_SIGN (-1.0f)

static float constf(uint32_t b){float f;memcpy(&f,&b,4);return f;}
static float rdf(const uint8_t *p,int o){float v;memcpy(&v,p+o,4);return v;}
static void wrf(uint8_t *p,int o,float v){memcpy(p+o,&v,4);}
static int32_t rdi(const uint8_t *p,int o){int32_t v;memcpy(&v,p+o,4);return v;}
static void wri(uint8_t *p,int o,int32_t v){memcpy(p+o,&v,4);}
static void wr16(uint8_t *p,int o,uint16_t v){memcpy(p+o,&v,2);}
static uint16_t rd16(const uint8_t *p,int o){uint16_t v;memcpy(&v,p+o,2);return v;}

void vehicleSimConfigDefault(VehicleSimConfig *c)
{
    c->tickRate=30.0f;c->driverScale=1.0f;c->automatic=1;c->abs=1;c->gripCondition=0;c->groundRgb=0x808080u;
    c->control=1;c->slot=0;c->sharedGround=NULL;c->sharedWallQuery=NULL;
}
static void groundRelease(VehicleSim *s){if (s->ownsGround) vehicleGroundGridFree(&s->ground);s->ownsGround=0;}

/* ------------------------------------------------------------------------------------------------ ground samples (decision e) */
/* The tyre model (0x8c0e054c) probes the hub point  P = row3 + lat*row0 + 0*row1 + z*row2  with lat = -halfTrack (even wheels) or
 * +halfTrack (odd wheels) and z = +0x3bc (wheels 0,1) or +0x3c0 (wheels 2,3), with the matrix of the start of the tick (it is
 * only rotated after the four wheel calls). The probe is an input of the verified port, so it is evaluated here, in the same order
 * of float operations as xform_point() of vehicle_tyre.c. */
static void hubPoint(float o[3],const float *m,const float v[3])
{
    o[0]=m[12];o[1]=m[13];o[2]=m[14];
    for (int r=0;r<3;r++) {
        float t0=v[r]*m[4*r],t1=v[r]*m[4*r+1],t2=v[r]*m[4*r+2];
        o[0]=o[0]+t0;o[1]=o[1]+t1;o[2]=o[2]+t2;
    }
}
static void fillGround(VehicleSim *s)
{
    float m[16];memcpy(m,s->car,sizeof m);
    float half=rdf(s->car,0x3b8),front=rdf(s->car,0x3bc),rear=rdf(s->car,0x3c0);
    for (int i=0;i<4;i++) {
        float local[3]={(i&1)?half:-half,0.0f,(i&2)?rear:front},p[3];
        hubPoint(p,m,local);
        vehicleGroundGridSample(&s->ground,p,&s->world.ground[i]);
    }
}
/* 0x8c099c2c terrain lookup used by the ground follow 0x8c0aa1ae. */
static float terrainFn(void *ctx,const float pos[3],float normalOut[3],int32_t *surfaceOut)
{
    const VehicleSim *s=ctx;
    int32_t flags;
    return vehicleGroundGridTerrain(&s->ground,pos,normalOut,surfaceOut ? surfaceOut : &flags);
}

/* ------------------------------------------------------------------------------------------------ wall probe 0x8c032ac0 */
/* The coarse wall probe and body constructor share the hull dimensions. The
 * probe uses the front wheel box for all four individual wheel queries. */
static void wallSpecForCar(VehicleWallSpec *w,const VehicleCarParams *p,const ContactBody *body)
{
    memset(w,0,sizeof *w);
    w->hullHalfX=body->extent[0];w->hullHalfZ=body->extent[2];
    w->wheelHalfX=p->wheelFront[0];w->wheelHalfZ=p->wheelFront[2];
}
/* 0x8c03c14e calls 0x8c032ac0(car, car, snapshot) after the main step; the second car argument is the record that is used, the
 * snapshot is never read. Shipped tune: glance 0.25, yaw gains 0 (0x8c0f1bf4..0x8c0f1c00). */
static void wallStep(void *car,void *car2,const float prev[16],void *ctx)
{
    VehicleSim *s=ctx;(void)car;(void)prev;
    const WallQueryGrid *query=s->config.sharedWallQuery;
    if (!query) query=&s->wallQuery;
    /* The callback uses a generic context; wallQueryGridFn only reads the index. */
    vehicleWallProbe((VehicleWallCar *)car2,&s->wallSpec,&vehicleWallShippedTune,wallQueryGridFn,(void *)query);
}

/* ------------------------------------------------------------------------------------------------ orientation helpers */
static void norm3(float *v)
{
    float l=sqrtf(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]);float inv=1.0f/l;v[0]*=inv;v[1]*=inv;v[2]*=inv;
}

/* ------------------------------------------------------------------------------------------------ world / step */
static void prepareWorld(VehicleSim *s)
{
    s->world.tickRate=s->config.tickRate;
    s->world.driverScale=s->config.driverScale;
    s->world.startWord=s->running?1:0;      /* *(int32_t*)0x8c53b384, set to 1 by 0x8c074228 when the race starts */
    s->world.gripCondition=s->config.gripCondition;
    s->world.trackLoaded=1;
    s->world.terrain=terrainFn;s->world.terrainCtx=s;
    s->world.tune=&s->tune;s->world.tyreTune=&s->tyreTune;
    fillGround(s);
}

/* 0x8c03ac00: the settling run after placement. The main step (0x8c0ab7b8, not the 0x8c03c14e entry: no pedal smoothing, no wall
 * step) runs 100 times; before every call x and z are put back and after every call the velocity (+0x40, +0x48) and angular rates
 * (+0x4c, +0x50, +0x54) are cleared, so only the height (+0x34, +0x44) and the suspension settle. */
static void settle(VehicleSim *s)
{
    uint8_t *car=s->car;
    float x=rdf(car,0x30),z=rdf(car,0x38);
    vehicleOrthonormalise((VehicleOrient*)(void*)car);                      /* 0x8c094f90 */
    for (int o=0x40;o<=0x54;o+=4) wrf(car,o,0.0f);                           /* the first pass also clears +0x44 */
    wrf(car,0x210,0.0f);
    for (int n=100;n>0;n-=2) {
        for (int k=0;k<2;k++) {
            wrf(car,0x30,x);wrf(car,0x38,z);
            prepareWorld(s);
            vehicleMainStep(car,&s->world,&s->globals);
            wrf(car,0x40,0.0f);wrf(car,0x48,0.0f);wrf(car,0x4c,0.0f);wrf(car,0x50,0.0f);wrf(car,0x54,0.0f);
        }
    }
}

/* 0x8c09d7e0: body pose from the car (position, unit heading from row 2 xz, no spin). */
static void bodySync(VehicleSim *s)
{
    const uint8_t *car=s->car;
    float x=rdf(car,0x20),z=rdf(car,0x28);
    float l2=z*z;l2=l2+x*x;float inv=1.0f/sqrtf(l2);
    s->bodyPosition.x=rdf(car,0x30);s->bodyPosition.z=rdf(car,0x38);
    s->bodyCos=x*inv;s->bodySin=z*inv;
}

int vehicleSimInit(VehicleSim *s,const VehicleCarParams *params,const ContactBody *body,const CollisionGrid *grid,
                   const VehicleSimConfig *config,float spawnX,float spawnZ,float dirX,float dirZ)
{
    if (!s || !params || !body || !grid) return 1;
    memset(s,0,sizeof *s);
    s->params=*params;
    if (config) s->config=*config;else vehicleSimConfigDefault(&s->config);
    vehicleMainDefaultTuning(&s->tune);vehicleTyreDefaultTuning(&s->tyreTune);
    if (s->config.sharedGround) {
        if (s->config.sharedGround->grid!=grid || !s->config.sharedGround->table) return 2;
        s->ground=*s->config.sharedGround;
    } else if (vehicleGroundGridInit(&s->ground,grid,s->config.groundRgb)) return 2;
    else s->ownsGround=1;
    uint8_t *car=s->car;
    /* record setup of the race init car loop (0x8c03b3e2) for list slot i: references base + i*stride (stored verbatim, never
     * dereferenced by the ports), control type D+0x04. Slot 0 with control 1 is exactly the former single player setup. */
    uint32_t i=(uint32_t)s->config.slot;
    VehicleSetupSlot slot={.mode=0,.specRef=0x8c51f544u+i*0x2b0u,.perCarRef=0x8c548b1cu+i*0x518u,.handleRef=0x8c5215dcu+i*0x440u,
                           .control=s->config.control,.autoFlag=s->config.automatic,.driveWord=s->config.abs,.defIndex=0};
    vehicleSetupCar(car,&s->params,&slot);
    vehicleSetupTuning(car);                              /* 0x8c03c048 at 0x8c03b6d4: springs, dampers, inertia, wheel limits */
    vehicleDeriveChassis((VehicleGroundCar*)(void*)car,s->config.tickRate);   /* 0x8c0aa12a: +0x3c4 / +0x3c8 spring rest offsets */
    int32_t nextHuman=0;vehicleSetupNumber(car,s->config.slot,&nextHuman);
    /* placement 0x8c03ad94 for one car: row2 = unit direction, row1 = up with the part along row2 removed, row0 = row1 x row2,
     * position (x, ground + 1.0, z), w word 1.0, zero velocity and rates */
    float d[3]={-dirX,0.0f,-dirZ};   /* the car travels along -row2 (front wheels at local -z): row2 points from the travel direction back */
    if (!(dirX*dirX+dirZ*dirZ>1e-8f)) {groundRelease(s);return 3;}
    norm3(d);
    float pos[3]={spawnX,0.0f,spawnZ},n[3];
    float h=terrainFn(s,pos,n,NULL);
    if (!(h>-9000.0f)) {groundRelease(s);return 4;}
    s->spawnGroundY=h;
    float up[3]={0.0f,1.0f,0.0f},dot=up[0]*d[0]+up[1]*d[1]+up[2]*d[2];
    for (int i=0;i<3;i++) up[i]=up[i]-dot*d[i];
    norm3(up);
    float right[3]={up[1]*d[2]-up[2]*d[1],up[2]*d[0]-up[0]*d[2],up[0]*d[1]-up[1]*d[0]};
    memset(car,0,0x40);
    memcpy(car,right,12);memcpy(car+0x10,up,12);memcpy(car+0x20,d,12);
    wrf(car,0x30,spawnX);wrf(car,0x34,h+1.0f);wrf(car,0x38,spawnZ);wrf(car,0x3c,1.0f);
    for (int o=0x40;o<=0x54;o+=4) wrf(car,o,0.0f);
    vehicleGroundCarColour(&s->ground,car);               /* 0x8c0ac8be */
    memset(&s->globals,0,sizeof s->globals);s->globals.loadScale=1.0f;
    s->running=0;
    memcpy(s->placed,car,sizeof s->placed);
    settle(s);
    /* collision body: radius, inverse inertia and the 0.5 inset hull as built by 0x8c032872 */
    CollisionStepBody b;memset(&b,0,sizeof b);
    b.extentX=body->extent[0];b.extentZ=body->extent[2];
    float diag=body->extent[2]*body->extent[2];diag=diag+body->extent[0]*body->extent[0];
    b.radius=sqrtf(diag);
    b.hullCount=4;memcpy(b.hull,body->local,sizeof body->local);
    b.solver.weight=1.0f;b.baseWeight=1.0f;b.solver.inverseInertia=1.0f/diag;
    if (!isfinite(diag) || diag<=0 || !isfinite(b.radius) || b.radius<=0) {groundRelease(s);return 5;}
    const WallQueryGrid *sharedWall=s->config.sharedWallQuery;
    int wallReady=sharedWall ? sharedWall->grid==grid && sharedWall->order!=NULL
        : wallQueryGridInit(&s->wallQuery,grid)==0;
    if (!wallReady) {
        groundRelease(s);
        return 6;
    }
    wallSpecForCar(&s->wallSpec,&s->params,body);
    s->bodyTemplate=b;
    bodySync(s);
    return 0;
}

void vehicleSimFree(VehicleSim *s){if (s) {groundRelease(s);wallQueryGridFree(&s->wallQuery);}}

void vehicleSimSetRunning(VehicleSim *s,int running)
{
    running=running!=0;
    if (running && !s->running) bodySync(s);  /* 0x8c074238 */
    if (!running) s->pendingShifts=VEHICLE_SHIFT_NONE;
    s->running=running;
}

void vehicleSimSetAutomatic(VehicleSim *s,bool automatic)
{
    if (s->config.automatic == automatic) return;
    s->config.automatic=automatic;
    wri(s->car,0x2e0,automatic);
    s->pendingShifts=VEHICLE_SHIFT_NONE;
}

void vehicleSimRequestShift(VehicleSim *s,VehicleShift shift)
{
    if (s->config.automatic || shift==VEHICLE_SHIFT_NONE) s->pendingShifts=VEHICLE_SHIFT_NONE;
    else s->pendingShifts|=(unsigned)shift;
}

void vehicleSimInputSet(VehicleSim *s,const VehicleSimInput *in){s->lastInput=*in;}

VehicleSimInput vehicleSimInputForPad(VehicleSimPad pad)
{
    const int steer = (int)pad.steer - 127;
    const int pedal = (int)pad.throttle - (int)pad.brake;
    float st = (float)steer / 127.0f, pd = (float)pedal / 255.0f;
    if (steer && abs(steer) < 127) st = ((float)steer + 0.5f) / 127.0f;
    if (pedal && abs(pedal) < 255) pd = ((float)pedal + copysignf(0.5f, pd)) / 255.0f;
    return (VehicleSimInput){.steer=st*STEER_SIGN,.pedal=pd};
}

void vehicleSimSettleAi(VehicleSim *s,float aiGripBase,float aiGripPedal)
{
    memcpy(s->car,s->placed,sizeof s->car);
    s->tune.aiGripBase=aiGripBase;s->tune.aiGripPedal=aiGripPedal;
    memset(&s->globals,0,sizeof s->globals);s->globals.loadScale=1.0f;
    s->running=0;
    settle(s);
    bodySync(s);
}

/* Input stage of LOOP A: 0x8c03c282 (mode 0), 0x8c03cd06, 0x8c0115fc. */
static void padStage(VehicleSim *s)
{
    uint8_t *car=s->car;
    float steer=s->lastInput.steer*STEER_SIGN,pedal=s->lastInput.pedal;
    if (steer>1.0f) steer=1.0f;
    if (steer<-1.0f) steer=-1.0f;
    float a=pedal>0.0f?pedal:0.0f,b=pedal<0.0f?-pedal:0.0f;
    if (s->lastInput.brake>b) b=s->lastInput.brake;
    if (a>1.0f) a=1.0f;
    if (b>1.0f) b=1.0f;
    /* 0x8c03c282 clears +0x32f, +0x330, +0x332 and stores steer, pedal A = sqrt(trigger), pedal B and the buttons. The scripted
     * pedal is already the pedal value (the sqrt of the analogue trigger curve is the pad's, not the car's). */
    car[0x32f]=0;car[0x330]=0;car[0x332]=0;
    car[0x32c]=s->lastInput.handbrake;
    car[0x32d]=(s->pendingShifts&VEHICLE_SHIFT_UP)!=0;
    car[0x32e]=s->config.automatic ? s->lastInput.reverse : (s->pendingShifts&VEHICLE_SHIFT_DOWN)!=0;
    s->pendingShifts=VEHICLE_SHIFT_NONE;
    wrf(car,0x320,steer);wrf(car,0x324,a);wrf(car,0x328,b);
}
/* The AI can reach its steering target exactly, leaving 0/0 in the
 * geometric controller (ai_geom.c). Keep that controller's observable
 * result intact. At the input boundary release just the bad axis, including
 * for finished cars that bypass the quantised write-back. All ordinary
 * input words go through unchanged, including values outside [-1,1]. */
static float inputAxis(uint8_t *car,int offset)
{
    float value=rdf(car,offset);
    if (fabsf(value)<=0x1p23f) return value;   /* even 255 * value fits in int32 */
    wrf(car,offset,0.0f);
    return 0.0f;
}

static void holdStage(VehicleSim *s)
{
    uint8_t *car=s->car;
    /* 0x8c03cd06: start hold */
    if (!s->running) {
        car[0x32c]=1;wrf(car,0x48,0.0f);wrf(car,0x40,0.0f);wri(car,0x314,0);wri(car,0x318,0);car[0x32d]=0;car[0x32e]=0;
    } else if (car[0x331]==0) {
        car[0x331]=1;wri(car,0x314,1);wri(car,0x318,1);
    }
    /* 0x8c0115fc: the input of every car, human or computer, is stored as bytes (steer 127+127*s, pedals 255*p,
     * truncated) and read back, until the car has finished (0x8c03bc64 and 0x8c03bcba test D+0x220). */
    {
        float st=inputAxis(car,0x320),pb=inputAxis(car,0x328),pa=inputAxis(car,0x324);
        float sv=127.0f*st;sv=sv+127.0f;
        uint8_t qs=(uint8_t)(int)sv,qb=(uint8_t)(int)(pb*255.0f),qa=(uint8_t)(int)(pa*255.0f);
        s->appliedPad=(VehicleSimPad){qs,qa,qb};
        if (s->directInput) return;
        wrf(car,0x320,((float)qs+constf(0xc2fe0000u))*constf(0x3c010204u));
        wrf(car,0x328,(float)qb*constf(0x3b808081u));
        wrf(car,0x324,(float)qa*constf(0x3b808081u));
    }
}

static int dynamics(VehicleSim *s,int pad)
{
    uint8_t *car=s->car;
    wr16(car,0x344,0);                         /* LOOP A clears the halfword before the car's tick */
    if (pad) padStage(s);
    holdStage(s);
    prepareWorld(s);
#ifdef VEHICLE_SIM_NO_WALL_PROBE
    VehiclePhysicsCallbacks cb={0};            /* A/B build: wall step 0x8c032ac0 not run */
#else
    VehiclePhysicsCallbacks cb={wallStep,NULL,s};  /* 0x8c032ac0 after the main step; it writes +0x344 = 2/4 before the body driver */
#endif
    int r=vehiclePhysicsStep(car,0,NULL,&s->world,&s->globals,&cb);
    s->lastGroundLost=r;
    for (int o=0x30;o<=0x54;o+=4) if (o!=0x3c && !isfinite(rdf(car,o))) return 1;
    return 0;
}
int vehicleSimDynamics(VehicleSim *s){return dynamics(s,1);}
int vehicleSimDynamicsRaw(VehicleSim *s){return dynamics(s,0);}

bool vehicleSimBodyCollisionActive(const VehicleSim *s)
{
    /* The start hold can also be requested after the race. The release byte
     * distinguishes that case from a car still waiting for its first GO. */
    return s->running || s->car[0x331]!=0;
}

/* 0x8c09d830 */
int vehicleSimBodyExport(const VehicleSim *s,CollisionStepBody *out)
{
    const uint8_t *car=s->car;
    CollisionStepBody b=s->bodyTemplate;
    b.solver.position=s->bodyPosition;
    b.orientationCos=s->bodyCos;b.orientationSin=s->bodySin;
    b.solver.velocity.x=rdf(car,0x30)-s->bodyPosition.x;
    b.solver.velocity.z=rdf(car,0x38)-s->bodyPosition.z;
    b.solver.angularRate=-rdf(car,0x50);
    b.solver.weight=1.0f;b.baseWeight=1.0f;
    b.pending=1;
    *out=b;
    if (!isfinite(b.solver.velocity.x) || !isfinite(b.solver.velocity.z) || !isfinite(b.solver.angularRate)) return 1;
    return 0;
}

/* 0x8c09d888 and the LOOP B wall loss */
int vehicleSimBodyImport(VehicleSim *s,const CollisionStepBody *bp)
{
    uint8_t *car=s->car;
    const CollisionStepBody b=*bp;
    float y=rdf(car,0x24);float t=y*y;t=-t;t=t+1.0f;float hgt=sqrtf(t);
    wrf(car,0x20,b.orientationCos*hgt);wrf(car,0x28,b.orientationSin*hgt);
    wrf(car,0x30,b.solver.position.x);wrf(car,0x38,b.solver.position.z);
    wrf(car,0x40,b.solver.velocity.x);wrf(car,0x48,b.solver.velocity.z);
    {float c50=rdf(car,0x50);float sum=b.solver.angularRate+c50;wrf(car,0x50,c50-sum);}
    if (b.solver.hitMask!=0) {
        wr16(car,0x344,(uint16_t)(int16_t)b.solver.hitMask);wr16(car,0x346,(uint16_t)(int16_t)b.solver.closingFlag);
        wrf(car,0x348,b.solver.record.x);wrf(car,0x350,b.solver.record.z);
        wrf(car,0x354,b.solver.recordNormal.x);wrf(car,0x35c,b.solver.recordNormal.z);
        float w=rdf(car,0xa4);w=w+rdf(car,0x110);w=w+rdf(car,0x17c);w=w+rdf(car,0x1e8);wrf(car,0x34c,w*0.25f);
    }
    vehicleOrthonormaliseUpFirst((VehicleOrient *)(void *)car);
    s->bodyPosition=b.solver.position;s->bodyCos=b.orientationCos;s->bodySin=b.orientationSin;
    /* 0x8c03bf20: a pure wall hit costs 4% of the speed every frame of the contact (+0x418 != 0: the player) */
    uint16_t flags=rd16(car,0x344);
    if ((flags&9) && flags==1 && rdi(car,0x418)!=0) {
        wrf(car,0x40,rdf(car,0x40)*constf(0x3f75c28fu));wrf(car,0x48,rdf(car,0x48)*constf(0x3f75c28fu));
    }
    for (int o=0x30;o<=0x54;o+=4) if (o!=0x3c && !isfinite(rdf(car,o))) return 1;
    return 0;
}

int vehicleSimCollide(VehicleSim *s,const CollisionGrid *grid)
{
    s->lastContacts=0;
    if (!vehicleSimBodyCollisionActive(s)) return 0;
    CollisionStepBody b;
    if (vehicleSimBodyExport(s,&b)) return 1;
    /* 0x8c09c214 */
    CollisionStepResult result;
    if (!collisionStep(&b,grid,false,&result)) return 2;
    s->lastContacts=result.contacts;
    return vehicleSimBodyImport(s,&b)?3:0;
}

int vehicleSimTick(VehicleSim *s,const CollisionGrid *grid,const VehicleSimInput *in)
{
    vehicleSimInputSet(s,in);
    int r=vehicleSimDynamics(s);
    if (r) return 10+r;
    r=vehicleSimCollide(s,grid);
    return r?20+r:0;
}

void vehicleSimGetPosition(const VehicleSim *s,float position[3])
{
    position[0]=rdf(s->car,0x30);
    position[1]=rdf(s->car,0x34);
    position[2]=rdf(s->car,0x38);
}

void vehicleSimGetState(const VehicleSim *s,VehicleSimState *o)
{
    const uint8_t *car=s->car;
    memset(o,0,sizeof *o);
    o->x=rdf(car,0x30);o->y=rdf(car,0x34);o->z=rdf(car,0x38);
    for (int i=0;i<3;i++) {o->forward[i]=-rdf(car,0x20+4*i);o->up[i]=rdf(car,0x10+4*i);o->displacement[i]=rdf(car,0x40+4*i);}
    o->yaw=pmAtan2f(o->forward[0],o->forward[2]);
    float fh=sqrtf(o->forward[0]*o->forward[0]+o->forward[2]*o->forward[2]);
    float dh=sqrtf(o->displacement[0]*o->displacement[0]+o->displacement[2]*o->displacement[2]);
    float along=fh>0?(o->displacement[0]*o->forward[0]+o->displacement[2]*o->forward[2])/fh:0.0f;
    o->speed=along*s->config.tickRate;
    o->speedMph=dh/(constf(0x44c9299au)/(constf(0x45610000u)*s->config.tickRate));
    o->yawRate=rdf(car,0x50);
    for (int i=0;i<4;i++) o->wheelCompression[i]=rdf(car,0x5c+0x6c*i+8);
    o->gear=rdi(car,0x314);
    o->handbrake=s->running && car[0x32c]!=0;
    o->contactFlags=rd16(car,0x344);o->contactClass=o->contactFlags?(int16_t)rd16(car,0x346):0;
    o->wallContacts=s->lastContacts;o->groundLost=s->lastGroundLost;
    o->engineRpm=rdf(car,0x304);o->throttle=rdf(car,0x324);o->maxRevs=rdf(car,0x220);
    o->soundPitch=(int8_t)((const uint8_t *)s->params.def)[0xfe];
}
