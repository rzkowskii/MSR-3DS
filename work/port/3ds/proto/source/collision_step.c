#include "collision_step.h"
#include <math.h>
#include <stddef.h>
#define MAX_CONTACTS 96
static void saveGround(CollisionStepBody *b)
{
    b->savedX=b->solver.position.x;b->savedZ=b->solver.position.z;
    b->savedCos=b->orientationCos;b->savedSin=b->orientationSin;
}
static void restorePose(CollisionStepBody *b)
{
    b->solver.position.x=b->savedX;b->solver.position.z=b->savedZ;
    b->orientationCos=b->savedCos;b->orientationSin=b->savedSin;
}
static float displacementBound(const CollisionStepBody *b)
{
    float vx=b->solver.velocity.x,vz=b->solver.velocity.z;
    float wr=b->solver.angularRate;wr=wr*b->radius;
    if (0.0f>wr) wr=-wr;
    volatile float p=vz*vz,q=vx*vx;
    float s=p+q;s=sqrtf(s);
    return s+wr;
}
/* 0x8c09cc7c with out==src (the only form the driver uses), time t. */
static void advance(CollisionStepBody *b,float t)
{
    if (b->solver.isStatic) return;
    volatile float m0=t*b->solver.angularRate;float tw=m0;
    volatile float m1=t*b->solver.velocity.x,m2=t*b->solver.velocity.z;
    float x=b->solver.position.x;x=x+m1;
    float z=b->solver.position.z;z=z+m2;
    volatile float m3=tw*b->orientationSin;float c=b->orientationCos;c=c+m3;
    b->orientationCos=c; /* native stores before re-reading (out aliases src) */
    volatile float m4=b->orientationCos*tw;float s=b->orientationSin-m4;
    b->solver.position.x=x;b->solver.position.z=z;
    float cc=c;
    volatile float s0=s*s,s1=c*c;
    float l2=s0+s1;l2=sqrtf(l2);float inv=1.0f/l2;
    b->orientationCos=cc*inv;b->orientationSin=s*inv;
    float r=b->radius;r=r+0.5f;
    b->aabbMinX=x-r;b->aabbMaxX=x+r;b->aabbMinZ=z-r;b->aabbMaxZ=r+z;
}
static bool scan(CollisionStepBody *b,const CollisionGrid *grid,bool disabled,bool build,
                   ContactWall *out,uint32_t cap,CollisionWallScan *r)
{
    ContactPoint *world=b->hullWorld;
    if (!contactWorldVertices(world,b->hull,b->hullCount,b->solver.position,b->orientationCos,b->orientationSin)) return false;
    ContactPolygon poly={b->solver.position,b->orientationCos,b->orientationSin,b->extentX,b->extentZ,b->hullCount,world};
    return collisionWallScan(grid,&poly,b->solver.velocity,b->radius,disabled,build,out,cap,r);
}
bool collisionStep(CollisionStepBody *in,const CollisionGrid *grid,bool disabled,CollisionStepResult *result)
{
    if (!in || !grid || !result || in->hullCount<3 || in->hullCount>8) return false;
    CollisionStepBody b=*in;CollisionStepResult res={0};
    float maxDisp=0.5f;bool onList=false;
    b.solver.contactClass=0;b.solver.hitMask=0;b.solver.closingFlag=0;
    if (!b.solver.isStatic) {
        saveGround(&b);advance(&b,1.0f);b.pending=1;
        CollisionWallScan probe;
        if (!scan(&b,grid,disabled,false,NULL,0,&probe)) return false;
        if (probe.hit) {
            onList=true;b.solver.contactClass=1;b.pending=0;
            float d=displacementBound(&b);if (d>maxDisp) maxDisp=d;
        }
    }
    float q=maxDisp/0.375f;q=q+0.9999f;
    int32_t n=(int32_t)q;n=n+1;
    float fN=(float)n,inv=1.0f/fN;
    if (onList) {
        restorePose(&b);
        b.solver.velocity.x=b.solver.velocity.x*inv;b.solver.velocity.z=b.solver.velocity.z*inv;
        b.solver.angularRate=b.solver.angularRate*inv;
    }
    if (n>0 && onList) for (int32_t i=0;i<n;i++) {
        ContactWall walls[MAX_CONTACTS];ContactSolverContact contacts[MAX_CONTACTS];ContactSolverContact *list[MAX_CONTACTS];
        saveGround(&b);
        b.aux20=-(b.solver.velocity.x*0.05f);b.aux24=0;b.aux28=b.solver.isStatic?10000000.0f:1.0f;b.aux2c=0;
        b.solver.contactClass=0;b.contactCount=0;
        saveGround(&b);
        uint32_t built=0;
        if (!b.solver.isStatic) {
            advance(&b,1.0f);
            if (b.pending==0) {
                CollisionWallScan sc;
                if (!scan(&b,grid,disabled,true,walls,MAX_CONTACTS,&sc)) return false;
                built=sc.built;res.contacts+=built;res.rejected+=sc.rejected; /* edges the port cannot represent are skipped, not fatal */
            }
        }
        /* The native active list is built by pushing at the head: reverse build order. */
        for (uint32_t k=0;k<built;k++) {
            const ContactWall *w=&walls[built-1-k];
            contacts[k]=(ContactSolverContact){.a=&b.solver,.b=NULL,.pointA=w->manifold.bodyOffset,.pointB=w->manifold.worldOffset,
                .extentA=w->extentMax,.extentB=w->wallMin,.normal=w->manifold.normal,.distanceSquared=w->manifold.distanceSquared,.inList=1};
            list[k]=&contacts[k];
        }
        b.contactCount=(uint8_t)(b.contactCount+built);
        float gain=0;ContactSolverParams params={0.3f,false,10.0f};
        contactSolve(list,built,&params,&gain);
        if (b.solver.contactClass==0) b.solver.weight=b.baseWeight;
        res.substeps++;
    }
    if (onList) {
        b.solver.velocity.x=b.solver.velocity.x*fN;b.solver.velocity.z=b.solver.velocity.z*fN;
        b.solver.angularRate=b.solver.angularRate*fN;
    }
    res.touched=onList;
    *in=b;*result=res;return true;
}
