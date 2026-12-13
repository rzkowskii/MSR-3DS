#include "carpairs_step.h"
#include "collision_wall.h"
#include <math.h>
#include <setjmp.h>
#include <string.h>
/* Native body offsets used here: +0 list link, +4/+8 position, +0xc/+0x10 cos/sin,
 * +0x14/+0x18 velocity, +0x1c spin, +0x20..+0x2c substep aux, +0x34..+0x40 AABB,
 * +0x44/+0x48 half extents, +0x4c radius, +0x50 inverse inertia, +0x54 weight,
 * +0x58 base weight, +0x5c state, +0x5d contact count, +0x5f pending, +0x60 static,
 * +0x61, +0x62 class, +0x63 closing, +0x64..+0x70 record, +0x88 world hull,
 * +0xc8 shape (count, local vertices), +0xcc contact-body list link, +0xd0..+0xdc pose.
 * Contact node: +0 free link, +4 hash chain, +0xc active link, +0x10/+0x30 points,
 * +0x18/+0x38 shares, +0x20/+0x24 and +0x40/+0x44 extents, +0x28/+0x48 bodies,
 * +0x2c/+0x2d and +0x4c/+0x4d feature bytes, +0x50/+0x54 normal, +0x58 stamp,
 * +0x60 distance squared, +0x64 in-list. FMAC is a rounded multiply then add. */
#define MAX_WALLS 64
#define MAX_SOLVE 192
typedef struct { CarpairsWorld *w; CarpairsResult *r; jmp_buf fail; } Ctx;
static uint8_t *at(Ctx *c,uint32_t a,uint32_t n)
{
    if (a<c->w->base || a-c->w->base>c->w->size || c->w->size-(a-c->w->base)<n) longjmp(c->fail,1);
    return c->w->image+(a-c->w->base);
}
static float rf(Ctx *c,uint32_t a){float v;memcpy(&v,at(c,a,4),4);return v;}
static void wf(Ctx *c,uint32_t a,float v){memcpy(at(c,a,4),&v,4);}
static uint32_t ru(Ctx *c,uint32_t a){uint32_t v;memcpy(&v,at(c,a,4),4);return v;}
static void wu(Ctx *c,uint32_t a,uint32_t v){memcpy(at(c,a,4),&v,4);}
static uint8_t r8(Ctx *c,uint32_t a){return *at(c,a,1);}
static void w8(Ctx *c,uint32_t a,uint8_t v){*at(c,a,1)=v;}
static float fmac(float fr0,float m,float n){volatile float t=fr0*m;return n+t;}
static uint32_t hullCount(Ctx *c,uint32_t b)
{
    uint32_t n=ru(c,ru(c,b+0xc8));
    if (n<3 || n>8) longjmp(c->fail,1);
    return n;
}
#define POOL (c->w->pool)
/* 0x8c09d6ba */
static void savePose(Ctx *c,uint32_t b)
{ wf(c,b+0xd8,rf(c,b+4));wf(c,b+0xdc,rf(c,b+8));wf(c,b+0xd0,rf(c,b+0xc));wf(c,b+0xd4,rf(c,b+0x10)); }
/* 0x8c09d6dc */
static void restorePose(Ctx *c,uint32_t b)
{ wf(c,b+4,rf(c,b+0xd8));wf(c,b+8,rf(c,b+0xdc));wf(c,b+0xc,rf(c,b+0xd0));wf(c,b+0x10,rf(c,b+0xd4)); }
/* 0x8c09d268 */
static float bound1(Ctx *c,uint32_t b)
{
    float vx=rf(c,b+0x14),vz=rf(c,b+0x18);
    float wr=rf(c,b+0x1c)*rf(c,b+0x4c);
    if (0.0f>wr) wr=-wr;
    float s=fmac(vx,vx,vz*vz);
    s=sqrtf(s);return s+wr;
}
/* 0x8c09d292 */
static float bound2(Ctx *c,uint32_t a,uint32_t b)
{
    float dx=rf(c,a+0x14)-rf(c,b+0x14),dz=rf(c,a+0x18)-rf(c,b+0x18);
    float wa=rf(c,a+0x1c)*rf(c,a+0x4c),wb=rf(c,b+0x1c)*rf(c,b+0x4c);
    if (0.0f>wa) wa=-wa;
    if (0.0f>wb) wb=-wb;
    float s=fmac(dx,dx,dz*dz);
    s=sqrtf(s);s=s+wa;return s+wb;
}
/* 0x8c09d226: bubble sort of the +0 linked list by +0x34 */
static void sortList(Ctx *c,uint32_t head)
{
    int changed;
    do {
        changed=0;uint32_t link=head,a=ru(c,link);
        while (a) {
            uint32_t b=ru(c,a);if (!b) break;
            if (rf(c,a+0x34)>rf(c,b+0x34)) {wu(c,a,ru(c,b));wu(c,b,a);wu(c,link,b);link=b;changed=1;}
            else {link=a;a=ru(c,a);}
        }
    } while (changed);
}
/* 0x8c09cc7c with out==src, t=1 */
static void advance(Ctx *c,uint32_t b)
{
    if (r8(c,b+0x60)) return;
    const float t=1.0f;
    float tw=t*rf(c,b+0x1c);
    float x=fmac(t,rf(c,b+0x14),rf(c,b+4));wf(c,b+4,x);
    float z=fmac(t,rf(c,b+0x18),rf(c,b+8));wf(c,b+8,z);
    float co=fmac(tw,rf(c,b+0x10),rf(c,b+0xc));
    wf(c,b+0xc,co);
    float s=rf(c,b+0xc)*tw;s=rf(c,b+0x10)-s;
    wf(c,b+0x10,s);
    float cc=rf(c,b+0xc);
    float l2=fmac(co,co,s*s);
    l2=sqrtf(l2);float inv=1.0f/l2;
    wf(c,b+0xc,cc*inv);
    wf(c,b+0x10,rf(c,b+0x10)*inv);
    float px=rf(c,b+4),r=rf(c,b+0x4c)+0.5f,pz=rf(c,b+8);
    wf(c,b+0x34,px-r);wf(c,b+0x3c,px+r);
    wf(c,b+0x38,pz-r);wf(c,b+0x40,r+pz);
}
/* 0x8c09cac0 */
static void worldHull(Ctx *c,uint32_t b)
{
    uint32_t shape=ru(c,b+0xc8),n=hullCount(c,b);
    for (uint32_t i=0;i<n;i++) {
        float lx=rf(c,shape+4+8*i),lz=rf(c,shape+8+8*i);
        float x=fmac(lx,rf(c,b+0x10),rf(c,b+4));x=fmac(lz,rf(c,b+0xc),x);wf(c,b+0x88+8*i,x);
        float t=rf(c,b+0xc)*lx;
        float z=rf(c,b+8)-t;z=fmac(lz,rf(c,b+0x10),z);wf(c,b+0x8c+8*i,z);
    }
}
/* 0x8c09cd2c: OBB separation on A's axes, 1.0 margin; true = separated */
static bool obbSeparated(Ctx *c,uint32_t A,uint32_t B)
{
    float dx=rf(c,B+4)-rf(c,A+4),dz=rf(c,B+8)-rf(c,A+8);
    float sA=rf(c,A+0x10),cA=rf(c,A+0xc);
    float lx=sA*dx;{float t=cA*dz;lx=lx-t;}
    float cB=rf(c,B+0xc),sB=rf(c,B+0x10);
    float lz=fmac(dx,cA,sA*dz);
    float t3=cA*sB;
    float sinr=sA*cB;sinr=sinr-t3;
    float cosr=fmac(cB,cA,sA*sB);
    if (0.0f>sinr) sinr=-sinr;
    if (0.0f>cosr) cosr=-cosr;
    float hxB=rf(c,B+0x44),hzB=rf(c,B+0x48);
    float ex=fmac(sinr,hzB,cosr*hxB);
    float ez=fmac(hzB,cosr,sinr*hxB);
    ex=ex+rf(c,A+0x44);float limX=ex+1.0f;
    ez=ez+rf(c,A+0x48);float limZ=ez+1.0f;
    if (lx>limX) return true;
    if (-limX>lx) return true;
    if (lz>limZ) return true;
    if (-limZ>lz) return true;
    return false;
}
/* 0x8c09cbb6: true if every vertex of X lies more than 1.0 outside one edge of Y */
static bool hullSeparated(Ctx *c,uint32_t X,uint32_t Y)
{
    uint32_t nY=hullCount(c,Y),cur=Y+0x88,prev=cur+8*(nY-1);
    for (uint32_t e=nY;e>0;e--,prev=cur,cur+=8) {
        float px=rf(c,cur),pz=rf(c,cur+4);
        float ez=pz-rf(c,prev+4);
        float ex=rf(c,prev)-px;
        float dx=rf(c,Y+4)-px,dz=rf(c,Y+8)-pz;
        float t=fmac(dx,ez,ex*dz);
        if (t>0.0f){ex=-ex;ez=-ez;}
        float l2=fmac(ez,ez,ex*ex);l2=sqrtf(l2);
        float inv=1.0f/l2;ex=ex*inv;ez=ez*inv;
        uint32_t nX=hullCount(c,X),cnt=0,v=X+0x88;
        for (uint32_t i=nX;i>0;i--,v+=8) {
            float vx=rf(c,v)-px,vz=rf(c,v+4)-pz;
            float s=fmac(vx,ez,ex*vz);
            if (s>1.0f) cnt++;
        }
        if (cnt==nX) return true;
    }
    return false;
}
static uint32_t bucket(Ctx *c,uint32_t a,uint32_t b){return POOL+0x10+4u*((((uint32_t)(a+b))>>2)&63u);}
/* 0x8c09d5b6 */
static uint32_t findPair(Ctx *c,uint32_t A,uint32_t B)
{
    for (uint32_t n=ru(c,bucket(c,A,B));n;n=ru(c,n+4)) {
        uint32_t a2=ru(c,n+0x28),b2=ru(c,n+0x48);
        if (a2==A && b2==B) return n;
        if (a2==B && b2==A) return n;
    }
    return 0;
}
/* 0x8c09d590 (hangs on an empty pool) */
static uint32_t allocNode(Ctx *c)
{
    uint32_t n=ru(c,POOL+4);
    if (!n) longjmp(c->fail,1);
    wu(c,POOL+4,ru(c,n));wu(c,n,0);return n;
}
/* 0x8c09d54a */
static void hashInsert(Ctx *c,uint32_t n)
{ uint32_t h=bucket(c,ru(c,n+0x28),ru(c,n+0x48));wu(c,n+4,ru(c,h));wu(c,h,n); }
/* 0x8c09d50a */
static uint32_t pairContact(Ctx *c,uint32_t A,uint32_t B)
{
    uint32_t n=findPair(c,A,B);
    if (!n) {n=allocNode(c);wu(c,n+0x28,A);wu(c,n+0x48,B);w8(c,n+0x64,0);hashInsert(c,n);}
    wu(c,n+0x58,ru(c,POOL));return n;
}
/* 0x8c09d1de */
static void registerContact(Ctx *c,uint32_t n)
{
    if (r8(c,n+0x64)==0) {wu(c,n+0xc,ru(c,POOL+0xc));wu(c,POOL+0xc,n);w8(c,n+0x64,1);}
    for (uint32_t q=n+0x10;q<n+0x50;q+=0x20) {
        uint32_t bd=ru(c,q+0x18);
        if (bd) {
            int8_t k=(int8_t)(r8(c,bd+0x5d)+1);w8(c,bd+0x5d,(uint8_t)k);
            if ((int32_t)k>(int32_t)ru(c,POOL+0x2190)) wu(c,POOL+0x2190,(uint32_t)(int32_t)k);
        }
    }
}
/* 0x8c09d600 */
static void purgeStale(Ctx *c)
{
    for (uint32_t i=0;i<0x100;i+=4) {
        uint32_t link=POOL+0x10+i;
        for (uint32_t n=ru(c,link);n;) {
            if (ru(c,n+0x58)!=ru(c,POOL)) {uint32_t nx=ru(c,n+4);wu(c,link,nx);wu(c,n,ru(c,POOL+4));wu(c,POOL+4,n);n=nx;}
            else {link=n+4;n=ru(c,n+4);}
        }
    }
    wu(c,POOL,ru(c,POOL)+1);
}
/* 0x8c09cfde: closest feature between the two hulls, both directions */
static void closestFeature(Ctx *c,uint32_t C)
{
    uint32_t A=ru(c,C+0x28),B=ru(c,C+0x48);
    if (!A || !B) longjmp(c->fail,1);
    worldHull(c,A);worldHull(c,B);
    wf(c,C+0x60,10000000.0f);
    uint32_t X=A,Y=B,sx=C+0x10,sy=C+0x30;
    for (int pass=0;pass<2;pass++) {
        uint32_t nX=hullCount(c,X);
        for (uint32_t i=0;i<nX;i++) {
            uint32_t v=X+0x88+8*i,nY=hullCount(c,Y),prev=Y+0x88+8*(nY-1);
            for (uint32_t j=0;j<nY;j++) {
                uint32_t cur=Y+0x88+8*j;
                float vx=rf(c,v),vz=rf(c,v+4),qx=rf(c,cur),qz=rf(c,cur+4);
                float dx=qx-vx,dz=qz-vz;
                float d2=fmac(dx,dx,dz*dz);
                if (rf(c,C+0x60)>d2) {
                    float inv=1.0f/sqrtf(d2);
                    wf(c,C+0x60,d2);
                    wf(c,C+0x50,inv*dx);wf(c,C+0x54,inv*dz);
                    wf(c,sx,vx);wf(c,sx+4,vz);wf(c,sy,qx);wf(c,sy+4,qz);
                    w8(c,sy+0x1d,0);w8(c,sx+0x1d,0);w8(c,sx+0x1c,(uint8_t)i);w8(c,sy+0x1c,(uint8_t)j);
                }
                float ex=rf(c,prev)-qx,ez=rf(c,prev+4)-qz,wz=vz-qz;
                float nex=-ex;
                float l2=fmac(ez,ez,nex*nex);
                float wx=vx-qx;
                float t=fmac(ex,wx,wz*ez);
                prev=cur;
                if (t>l2) continue;
                if (0.0f>t) continue;
                float inv=1.0f/sqrtf(l2);
                float px=nex*inv,pz=ez*inv;
                float s=fmac(pz,wx,wz*px);
                float s2=s*s;
                if (!(rf(c,C+0x60)>s2)) continue;
                float il=1.0f/sqrtf(l2);
                wf(c,C+0x60,s2);
                float ux=il*ez,uxx=ex*il,u=wz*ux;
                wf(c,C+0x50,il*pz);
                u=fmac(uxx,wx,u);
                wf(c,C+0x54,il*px);
                float fx=fmac(uxx,u,qx);wf(c,sy,fx);
                float fz=fmac(ux,u,qz);wf(c,sy+4,fz);
                wf(c,sx,vx);wf(c,sx+4,vz);
                w8(c,sx+0x1d,0);w8(c,sy+0x1d,1);w8(c,sx+0x1c,(uint8_t)i);w8(c,sy+0x1c,(uint8_t)j);
            }
        }
        uint32_t t=X;X=Y;Y=t;t=sx;sx=sy;sy=t;
    }
}
/* 0x8c09ca0a */
static bool mayInteract(Ctx *c,uint32_t A,uint32_t B)
{
    c->r->pairsTested++;
    float dx=rf(c,B+4)-rf(c,A+4),dz=rf(c,B+8)-rf(c,A+8);
    float r=rf(c,A+0x4c)+rf(c,B+0x4c);
    float d2=fmac(dx,dx,dz*dz);
    float rr=r+1.0f;float rr2=rr*rr;
    if (d2>rr2) return false;
    if (obbSeparated(c,A,B)) return false;
    if (obbSeparated(c,B,A)) return false;
    worldHull(c,A);worldHull(c,B);
    if (hullSeparated(c,A,B)) return false;
    if (hullSeparated(c,B,A)) return false;
    uint32_t C=pairContact(c,A,B);
    closestFeature(c,C);
    if (rf(c,C+0x60)>1.0f) return false;
    return true;
}
/* 0x8c09d65c */
static void extents(Ctx *c,uint32_t omin,uint32_t omax,uint32_t b,float nx,float nz)
{
    float mn=1000000000.0f,mx=-1000000000.0f;
    uint32_t n=hullCount(c,b),v=b+0x88;
    for (uint32_t i=0;i<n;i++,v+=8) {
        float px=rf(c,v)-rf(c,b+4),pz=rf(c,v+4)-rf(c,b+8);
        float d=fmac(px,nx,nz*pz);
        if (mn>d) mn=d;
        if (d>mx) mx=d;
    }
    wf(c,omin,mn+(-0.5f));wf(c,omax,mx+0.5f);
}
/* 0x8c09d2e0 */
static void finishPair(Ctx *c,uint32_t C)
{
    float nx=rf(c,C+0x50),nz=rf(c,C+0x54);
    float l2=fmac(nx,nx,nz*nz);l2=sqrtf(l2);float il=1.0f/l2;
    wf(c,C+0x50,rf(c,C+0x50)*il);wf(c,C+0x54,rf(c,C+0x54)*il);
    uint32_t A=ru(c,C+0x28),B=ru(c,C+0x48);float W=0.0f;
    if (A && B) {
        float dx=rf(c,B+4)-rf(c,A+4),dz=rf(c,B+8)-rf(c,A+8);
        float d=fmac(rf(c,C+0x50),dx,dz*rf(c,C+0x54));
        if (0.0f>d) {wf(c,C+0x50,-rf(c,C+0x50));wf(c,C+0x54,-rf(c,C+0x54));}
    }
    if (A) {extents(c,C+0x20,C+0x24,A,rf(c,C+0x50),rf(c,C+0x54));W=W+rf(c,A+0x54);}
    if (B) {extents(c,C+0x40,C+0x44,B,rf(c,C+0x50),rf(c,C+0x54));W=W+rf(c,B+0x54);}
    float iw=1.0f/W;
    if (A) wf(c,C+0x18,rf(c,B+0x54)*iw);
    if (B) wf(c,C+0x38,rf(c,A+0x54)*iw);
}
/* 0x8c09c596 */
static void allPairs(Ctx *c)
{
    for (uint32_t a=ru(c,POOL+0x2198);a;a=ru(c,a+0xcc))
        for (uint32_t b=ru(c,a+0xcc);b;b=ru(c,b+0xcc)) {
            if (r8(c,b+0x60)==0 || r8(c,a+0x60)==0) {
                if (mayInteract(c,a,b)) {
                    uint32_t C=pairContact(c,a,b);closestFeature(c,C);
                    if (1.0f>rf(c,C+0x60)) {finishPair(c,C);registerContact(c,C);c->r->pairContacts++;}
                }
            }
        }
}
/* 0x8c0df6f8 via the verified scan port; build allocates like 0x8c0dfa64 */
static bool wallScan(Ctx *c,uint32_t b,bool build)
{
    ContactPoint world[8];uint32_t n=hullCount(c,b);
    for (uint32_t i=0;i<n;i++) world[i]=(ContactPoint){rf(c,b+0x88+8*i),rf(c,b+0x8c+8*i)};
    ContactPolygon poly={{rf(c,b+4),rf(c,b+8)},rf(c,b+0xc),rf(c,b+0x10),rf(c,b+0x44),rf(c,b+0x48),n,world};
    ContactWall walls[MAX_WALLS];CollisionWallScan sc;
    if (!collisionWallScan(c->w->grid,&poly,(ContactPoint){rf(c,b+0x14),rf(c,b+0x18)},rf(c,b+0x4c),c->w->wallsDisabled,build,
                           walls,MAX_WALLS,&sc)) longjmp(c->fail,1);
    c->r->rejected+=sc.rejected;
    for (uint32_t i=0;i<sc.built;i++) {
        const ContactWall *wl=&walls[i];uint32_t C=allocNode(c);
        wu(c,C+0x28,b);wu(c,C+0x48,0);hashInsert(c,C);
        wf(c,C+0x60,10000000.0f);registerContact(c,C);wu(c,C+0x58,ru(c,POOL));
        wf(c,C+0x10,wl->manifold.bodyOffset.x);wf(c,C+0x14,wl->manifold.bodyOffset.z);wf(c,C+0x18,1.0f);
        wf(c,C+0x20,wl->extentMin);wf(c,C+0x24,wl->extentMax);
        wf(c,C+0x30,wl->manifold.worldOffset.x);wf(c,C+0x34,wl->manifold.worldOffset.z);wf(c,C+0x38,0.0f);
        wf(c,C+0x40,wl->wallMin);wf(c,C+0x44,wl->wallMax);
        wf(c,C+0x50,wl->manifold.normal.x);wf(c,C+0x54,wl->manifold.normal.z);wf(c,C+0x60,wl->manifold.distanceSquared);
        c->r->wallContacts++;
    }
    return sc.hit;
}
/* 0x8c09c64e via the verified solver port: native records are gathered, solved, written back */
static void solve(Ctx *c)
{
    static ContactSolverBody bodies[MAX_SOLVE];static uint32_t addr[MAX_SOLVE];
    static ContactSolverContact contacts[MAX_SOLVE];static ContactSolverContact *list[MAX_SOLVE];static uint32_t caddr[MAX_SOLVE];
    uint32_t nb=0,nc=0;
    for (uint32_t b=ru(c,POOL+0x2198);b;b=ru(c,b+0xcc)) {
        if (nb>=MAX_SOLVE) longjmp(c->fail,1);
        ContactSolverBody *s=&bodies[nb];addr[nb++]=b;
        s->position=(ContactPoint){rf(c,b+4),rf(c,b+8)};s->velocity=(ContactPoint){rf(c,b+0x14),rf(c,b+0x18)};
        s->angularRate=rf(c,b+0x1c);s->inverseInertia=rf(c,b+0x50);s->weight=rf(c,b+0x54);
        s->contactClass=(int8_t)r8(c,b+0x5c);s->isStatic=(int8_t)r8(c,b+0x60);s->hitMask=(int8_t)r8(c,b+0x62);s->closingFlag=(int8_t)r8(c,b+0x63);
        s->record=(ContactPoint){rf(c,b+0x64),rf(c,b+0x68)};s->recordNormal=(ContactPoint){rf(c,b+0x6c),rf(c,b+0x70)};
    }
    for (uint32_t n=ru(c,POOL+0xc);n;n=ru(c,n+0xc)) {
        if (nc>=MAX_SOLVE) longjmp(c->fail,1);
        ContactSolverContact *k=&contacts[nc];caddr[nc]=n;list[nc++]=k;
        uint32_t A=ru(c,n+0x28),B=ru(c,n+0x48);k->a=k->b=NULL;
        for (uint32_t i=0;i<nb;i++) {if (addr[i]==A) k->a=&bodies[i];if (addr[i]==B) k->b=&bodies[i];}
        if ((A && !k->a) || (B && !k->b)) longjmp(c->fail,1);
        k->pointA=(ContactPoint){rf(c,n+0x10),rf(c,n+0x14)};k->pointB=(ContactPoint){rf(c,n+0x30),rf(c,n+0x34)};
        k->extentA=rf(c,n+0x24);k->extentB=rf(c,n+0x40);k->normal=(ContactPoint){rf(c,n+0x50),rf(c,n+0x54)};
        k->distanceSquared=rf(c,n+0x60);k->inList=r8(c,n+0x64);
    }
    ContactSolverParams p={rf(c,POOL+0x2194),c->w->speedWeights,c->w->speedWeight};
    contactSolve(list,nc,&p,&c->w->angularGain);
    for (uint32_t i=0;i<nb;i++) {
        const ContactSolverBody *s=&bodies[i];uint32_t b=addr[i];
        wf(c,b+4,s->position.x);wf(c,b+8,s->position.z);wf(c,b+0x14,s->velocity.x);wf(c,b+0x18,s->velocity.z);
        wf(c,b+0x1c,s->angularRate);wf(c,b+0x54,s->weight);
        w8(c,b+0x5c,(uint8_t)s->contactClass);w8(c,b+0x62,(uint8_t)s->hitMask);w8(c,b+0x63,(uint8_t)s->closingFlag);
        wf(c,b+0x64,s->record.x);wf(c,b+0x68,s->record.z);wf(c,b+0x6c,s->recordNormal.x);wf(c,b+0x70,s->recordNormal.z);
    }
    for (uint32_t i=0;i<nc;i++) w8(c,caddr[i]+0x64,contacts[i].inList);
}
/* 0x8c09c3f0 */
static void broadPair(Ctx *c,uint32_t a,uint32_t b,float *pmax)
{
    if (!mayInteract(c,a,b)) return;
    if (r8(c,a+0x5c)==0) {wu(c,a+0xcc,ru(c,POOL+0x2198));wu(c,POOL+0x2198,a);w8(c,a+0x5c,2);w8(c,a+0x62,8);}
    if (r8(c,b+0x5c)==0) {wu(c,b+0xcc,ru(c,POOL+0x2198));wu(c,POOL+0x2198,b);w8(c,b+0x5c,3);w8(c,b+0x62,8);}
    float d=bound2(c,a,b);
    w8(c,a+0x61,0);w8(c,b+0x61,0);
    if (d>*pmax) *pmax=d;
}
/* 0x8c09c470 */
static void substep(Ctx *c,bool pairs)
{
    wu(c,POOL+0xc,0);wu(c,POOL+0x2190,0);
    for (uint32_t b=ru(c,POOL+0x2198);b;b=ru(c,b+0xcc)) {
        savePose(c,b);
        float t=rf(c,b+0x14)*0.05f;t=-t;wf(c,b+0x20,t);wf(c,b+0x24,0.0f);
        wf(c,b+0x28,r8(c,b+0x60)?10000000.0f:1.0f);wf(c,b+0x2c,0.0f);
        w8(c,b+0x5c,0);w8(c,b+0x5d,0);
        savePose(c,b);
        if (r8(c,b+0x60)==0) {
            advance(c,b);
            if (r8(c,b+0x5f)==0) {worldHull(c,b);wallScan(c,b,true);}
        }
    }
    if (pairs) allPairs(c);
    wu(c,POOL+0x2190,10);wf(c,POOL+0x2194,0.3f);
    solve(c);
    for (uint32_t b=ru(c,POOL+0x2198);b;b=ru(c,b+0xcc)) if (r8(c,b+0x5c)==0) wf(c,b+0x54,rf(c,b+0x58));
    purgeStale(c);
    c->r->substeps++;
}
static int32_t ftrc(float f)
{
    if (f!=f) return INT32_MIN;
    if (f>=2147483648.0f) return INT32_MAX;
    if (f<=-2147483648.0f) return INT32_MIN;
    return (int32_t)f;
}
bool carpairsStep(CarpairsWorld *world,uint32_t list,bool pairs,CarpairsResult *result)
{
    if (!world || !result || !world->image || !world->grid) return false;
    Ctx ctx;ctx.w=world;ctx.r=result;Ctx *c=&ctx;
    *result=(CarpairsResult){0};
    if (setjmp(ctx.fail)) return false;
    /* validate the whole list before any write */
    {
        uint32_t k=0;
        for (uint32_t b=ru(c,list);b;b=ru(c,b)) {(void)at(c,b,0xe0);hullCount(c,b);if (++k>4096) return false;}
        (void)at(c,POOL,0x219c);
    }
    float maxDisp=0.5f;
    world->substepBias=1;world->substepSize=0.375f;
    world->gridFocusX=world->focusX;world->gridFocusZ=world->focusZ;
    wu(c,POOL+0x2198,0);
    for (uint32_t b=ru(c,list);b;b=ru(c,b)) {
        w8(c,b+0x5c,0);w8(c,b+0x62,0);w8(c,b+0x63,0);
        if (r8(c,b+0x60)) continue;
        savePose(c,b);
        advance(c,b);
        w8(c,b+0x5f,1);
        worldHull(c,b);
        if (wallScan(c,b,false)) {
            wu(c,b+0xcc,ru(c,POOL+0x2198));wu(c,POOL+0x2198,b);
            w8(c,b+0x5c,1);w8(c,b+0x5f,0);
            float d=bound1(c,b);
            if (d>maxDisp) maxDisp=d;
        }
    }
    sortList(c,list);
    purgeStale(c);
    if (pairs) {
        for (uint32_t a=ru(c,list);a;a=ru(c,a))
            for (uint32_t b=ru(c,a);b;b=ru(c,b)) {
                if (rf(c,b+0x34)>rf(c,a+0x3c)) break;
                if (r8(c,b+0x60)==0 || r8(c,a+0x60)==0) broadPair(c,a,b,&maxDisp);
            }
    }
    float q=maxDisp/world->substepSize;
    q=q+0.9999f;
    int32_t n=ftrc(q);n=(int32_t)((uint32_t)n+(uint32_t)world->substepBias);
    if (world->maxSubsteps && n>(int32_t)world->maxSubsteps) return false;
    float fN=(float)n;
    float inv=1.0f/fN;
    for (uint32_t b=ru(c,POOL+0x2198);b;b=ru(c,b+0xcc)) {
        restorePose(c,b);
        wf(c,b+0x14,rf(c,b+0x14)*inv);wf(c,b+0x18,rf(c,b+0x18)*inv);wf(c,b+0x1c,rf(c,b+0x1c)*inv);
    }
    if (n>0) {int32_t i=0;do {substep(c,pairs);i++;} while (i<n);}
    for (uint32_t b=ru(c,POOL+0x2198);b;b=ru(c,b+0xcc)) {
        wf(c,b+0x14,rf(c,b+0x14)*fN);wf(c,b+0x18,rf(c,b+0x18)*fN);wf(c,b+0x1c,rf(c,b+0x1c)*fN);
    }
    return true;
}
