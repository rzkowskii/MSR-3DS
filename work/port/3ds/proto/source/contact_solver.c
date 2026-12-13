#include "contact_solver.h"
#include <math.h>
static float fmac(float fr0,float m,float acc){volatile float t=fr0*m;return acc+t;} /* separate rounded multiply, then add */
static ContactPoint pointVelocity(const ContactSolverBody *b,ContactPoint p)
{
    float dx=p.x-b->position.x,dz=p.z-b->position.z;
    volatile float t=dx*b->angularRate;
    return (ContactPoint){fmac(b->angularRate,dz,b->velocity.x),b->velocity.z-t};
}
static void applyImpulse(ContactSolverBody *b,ContactPoint p,float vx,float vz,float weight,float gain)
{
    if (b->isStatic) return;
    b->angularRate=b->angularRate*0.99f;
    b->velocity.x=fmac(weight,1.0f*vx,b->velocity.x);
    b->velocity.z=fmac(weight,1.0f*vz,b->velocity.z);
    float rz=p.z-b->position.z,rx=p.x-b->position.x;
    volatile float t1=vx*rz,t2=vz*rx;
    float torque=t1-t2;
    float q=b->inverseInertia*torque;
    q=q*weight;
    b->angularRate=fmac(gain,q,b->angularRate);
}
static void depenetrate(ContactSolverBody *a,ContactSolverBody *b,const ContactSolverContact *c,float gain)
{
    float nx=c->normal.x,nz=c->normal.z,ea=c->extentA,eb=c->extentB;
    if (a){ea=fmac(a->position.x,nx,ea);ea=fmac(a->position.z,nz,ea);}
    if (b){eb=fmac(b->position.x,nx,eb);eb=fmac(b->position.z,nz,eb);}
    float pen=ea-eb;
    if (a && b) pen=pen*0.5f;
    pen=pen*gain;
    if (b && !b->isStatic){b->position.x=fmac(pen,nx,b->position.x);b->position.z=fmac(pen,nz,b->position.z);}
    if (a && !a->isStatic){
        volatile float tx=pen*nx,tz=pen*nz;
        a->position.x=a->position.x-tx;a->position.z=a->position.z-tz;
    }
}
void contactSolve(ContactSolverContact *const *list,uint32_t count,const ContactSolverParams *params,float *gain)
{
    for (int pass=0;pass<2;pass++) for (uint32_t i=0;i<count;i++) {
        ContactSolverContact *c=list[i];
        ContactSolverBody *A=c->a,*B=c->b;
        float sumW=0;ContactPoint vA={0,0},vB={0,0};
        c->inList=0;
        if (!B && c->distanceSquared>0.25f) continue;
        float nx=c->normal.x,nz=c->normal.z;
        depenetrate(A,B,c,params->positionGain);
        if (A) {
            if (B && params->speedWeights) {
                volatile float p=A->velocity.z*A->velocity.z,q=B->velocity.z*B->velocity.z;
                float sa=fmac(A->velocity.x,A->velocity.x,p),sb=fmac(B->velocity.x,B->velocity.x,q);
                if (sa>sb){B->weight=params->speedWeight;A->weight=1.0f;}
                else {A->weight=params->speedWeight;B->weight=1.0f;}
            }
            if (!A->isStatic && B) {
                if (!params->speedWeights && B->weight>A->weight*2.0f) A->weight=B->weight*0.5f;
                A->contactClass=4;A->hitMask=8;
            } else {A->contactClass=5;A->hitMask=1;}
            A->record=(ContactPoint){fmac(0.5f,nx,c->pointA.x),fmac(0.5f,nz,c->pointA.z)};
            A->recordNormal=(ContactPoint){-nx,-nz};
            vA=pointVelocity(A,c->pointA);
            sumW=sumW+A->weight;
        }
        if (B) {
            if (!B->isStatic && A) {
                if (!params->speedWeights && A->weight>B->weight*2.0f) B->weight=A->weight*0.5f;
                B->contactClass=6;B->hitMask=8;B->recordNormal=(ContactPoint){nx,nz};
            } else {B->contactClass=7;B->hitMask=1;B->recordNormal=(ContactPoint){-nx,-nz};}
            B->record=(ContactPoint){fmac(0.5f,nx,c->pointA.x),fmac(0.5f,nz,c->pointA.z)}; /* original uses A's point */
            vB=pointVelocity(B,c->pointB);
            sumW=sumW+B->weight;
        }
        float inv=1.0f/sumW,dvx=vB.x-vA.x,dvz=vB.z-vA.z;
        volatile float t0=dvz*nz;
        float dn=fmac(nx,dvx,t0);
        float vx=nx*dn,vz=nz*dn;
        if (A && B) {
            float dx=B->position.x-A->position.x,dz=B->position.z-A->position.z;
            volatile float l0=dz*dz;
            float l2=fmac(dx,dx,l0),il=1.0f/sqrtf(l2),uz=dz*il,ux=dx*il;
            volatile float s0=uz*A->velocity.z;
            float s=fmac(A->velocity.x,ux,s0);
            volatile float t1=ux*B->velocity.x,t2=uz*B->velocity.z;
            float t=-t1-t2;
            if (s>t) A->closingFlag=1; else B->closingFlag=1;
            volatile float d0=vz*dz;
            float dot=fmac(dx,vx,d0);
            if (dot>0) continue;
        }
        float g=0.5f;if (A && B) g=0.4f;
        *gain=g;
        if (A) applyImpulse(A,c->pointA,vx,vz,A->weight*inv,g);
        if (B) applyImpulse(B,c->pointB,-vx,-vz,B->weight*inv,g);
    }
}
