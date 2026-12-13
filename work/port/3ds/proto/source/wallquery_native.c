#include "wallquery_core.h"
#include <math.h>
#include <string.h>
/* Port of 0x8c09ae6e and its helpers 0x8c09baec, 0x8c09adc0, 0x8c02bfdc; see wallquery.h and qa/WALLQUERY.md. */

/* Every product goes through a volatile so a compiler may not fuse it into the following add (SH-4 FMAC is modelled as a
 * rounded multiply followed by a rounded add, like the oracle). Build with -ffp-contract=off as well. */
static float fmul(float a,float b){volatile float p=a*b;return p;}
static float fadd(float a,float b){volatile float s=a+b;return s;}
static float fsub(float a,float b){volatile float s=a-b;return s;}
static float fdiv(float a,float b){volatile float s=a/b;return s;}
static float rdf(const uint8_t *p){float v;memcpy(&v,p,4);return v;}
static int32_t rdi(const uint8_t *p){int32_t v;memcpy(&v,p,4);return v;}

/* FTRC: truncate towards zero. In range this is exact and verified. Out of range the SH-4 saturates (assumed: NaN and positive
 * overflow 0x7fffffff, negative overflow 0x80000000). The oracle (Ghidra's float to int model) wraps a finite out of range value
 * to its low 32 bits, saturates infinities and values beyond +-9.2e18 and turns NaN into 0; WALLQUERY_ORACLE_FTRC selects that
 * model (the check uses it for cell indices outside int32: coordinates beyond 2^31 cells, NaN, infinities). */
#ifdef WALLQUERY_ORACLE_FTRC
static int32_t ftrc(float v)
{
    if (v!=v) return 0;
    if (v>=2147483648.0f||v<=-2147483648.0f) {
        if (v>=9.2e18f) return 0x7fffffff;
        if (v<=-9.2e18f) return (int32_t)0x80000000u;
        return (int32_t)(uint32_t)(uint64_t)(int64_t)v;
    }
    return (int32_t)v;
}
#else
static int32_t ftrc(float v)
{
    if (v!=v) return 0x7fffffff;
    if (v>=2147483648.0f) return 0x7fffffff;
    if (v<=-2147483648.0f) return (int32_t)0x80000000u;
    return (int32_t)v;
}
#endif
static int32_t cell_index(float v){return ftrc(v);}

void wallQueryZeroNormal(WallQueryOut *out)
{
    if (out) {out->normal[0]=0.0f;out->normal[1]=0.0f;out->normal[2]=0.0f;}
}

void wallQueryBegin(WallQueryState *q,float ox,float oz,float invCell,const float pos[3],WallQueryOut *out,
                    float dx,float dz,float halfX,float halfZ,int32_t win[4])
{
    q->result=0;q->out=out;q->ox=ox;q->oz=oz;
    float len2=fadd(fmul(dx,dx),fmul(dz,dz));
    float inv=fdiv(1.0f,sqrtf(len2));
    dx=fmul(dx,inv);dz=fmul(dz,inv);
    q->dx=dx;q->dz=dz;q->hx=halfX;q->hz=halfZ;
    q->px=fsub(pos[0],ox);q->pz=fsub(pos[2],oz);memcpy(&q->py,&pos[1],4);memcpy(&q->posY,&pos[1],4);
    float adx=dx>0.0f?dx:-dx,adz=dz>0.0f?dz:-dz;
    float ex=fadd(fmul(adx,halfZ),fmul(halfX,adz));
    float ez=fadd(fmul(adz,halfZ),fmul(halfX,adx));
    q->maxX=fadd(q->px,ex);q->minX=fsub(q->px,ex);q->minZ=fsub(q->pz,ez);q->maxZ=fadd(q->pz,ez);
    int32_t ix0=cell_index(fmul(q->minX,invCell)),ix1=cell_index(fmul(q->maxX,invCell));
    int32_t iz0=cell_index(fmul(q->minZ,invCell)),iz1=cell_index(fmul(q->maxZ,invCell));
    int32_t sx=(int32_t)((uint32_t)ix1-(uint32_t)ix0),sz=(int32_t)((uint32_t)iz1-(uint32_t)iz0);
    if (sx<0) sx=0; else if (sx>4) sx=4;
    if (sz<0) sz=0; else if (sz>4) sz=4;
    win[0]=ix0;win[1]=(int32_t)((uint32_t)ix0+(uint32_t)sx);win[2]=iz0;win[3]=(int32_t)((uint32_t)iz0+(uint32_t)sz);
}

/* 0x8c09baec: outcode of a vertex against the rectangle: 1 across < -halfX, 2 across > halfX, 4 along < -halfZ, 8 along > halfZ. */
static uint32_t outcode(const WallQueryState *q,const uint8_t *v)
{
    float rx=fsub(rdf(v),q->px),rz=fsub(rdf(v+8),q->pz);
    float along=fadd(fmul(rx,q->dx),fmul(q->dz,rz));
    float across=fsub(fmul(q->dx,rz),fmul(q->dz,rx));
    uint32_t c=0;
    if (-q->hx>across) c|=1;
    if (across>q->hx) c|=2;
    if (-q->hz>along) c|=4;
    if (along>q->hz) c|=8;
    return c;
}

/* 0x8c09adc0(A, B, centre, (ux,uz), h): clips the segment A-B in place to the slab |(p - centre).u| <= h. The end with the
 * larger projection is clipped first; the second clip reuses h (not the projection) when the first one happened. */
static void clip(float *A,float *B,const WallQueryState *q,float ux,float uz,float h)
{
    float sA=fadd(fmul(ux,fsub(A[0],q->px)),fmul(fsub(A[2],q->pz),uz));
    float sB=fadd(fmul(ux,fsub(B[0],q->px)),fmul(fsub(B[2],q->pz),uz));
    float *L=A,*H=B,sL=sA,f4=sB;
    if (sA>sB) {L=B;H=A;sL=sB;f4=sA;}
    if (f4>h) {
        float t=fdiv(fsub(h,sL),fsub(f4,sL));
        H[0]=fadd(fmul(t,fsub(H[0],L[0])),L[0]);
        f4=h;
        H[1]=fadd(fmul(t,fsub(H[1],L[1])),L[1]);
        H[2]=fadd(fmul(t,fsub(H[2],L[2])),L[2]);
    }
    float nh=-h;
    if (nh>sL) {
        float t=fdiv(fsub(nh,f4),fsub(sL,f4));
        L[0]=fadd(fmul(t,fsub(L[0],H[0])),H[0]);
        L[1]=fadd(fmul(t,fsub(L[1],H[1])),H[1]);
        L[2]=fadd(fmul(t,fsub(L[2],H[2])),H[2]);
    }
}

/* 0x8c02bfdc: v *= 1/sqrt(FIPR(v,v)) (fourth lane zero), written z, y, x. */
static void normalise(float v[3])
{
    volatile float p0=v[0]*v[0],p1=v[1]*v[1],p2=v[2]*v[2],p3=0.0f*0.0f;
    float s=0.0f;s=s+p0;s=s+p1;s=s+p2;s=s+p3;
    float inv=fdiv(1.0f,sqrtf(s));
    v[2]=fmul(v[2],inv);v[1]=fmul(v[1],inv);v[0]=fmul(v[0],inv);
}

/* The body of the edge loop (0x8c09b4f4 .. 0x8c09ba76). */
void wallQueryEdge(WallQueryState *q,const uint8_t *va,const uint8_t *vb,uint32_t flags)
{
    float ax=rdf(va),az=rdf(va+8),bx=rdf(vb),bz=rdf(vb+8);
    if (az>q->maxZ) return;                       /* z range (assumes a.z <= b.z, like the data) */
    if (q->minZ>bz) return;
    if (bx>ax) {                                  /* x range */
        if (q->minX>bx) return;
        if (ax>q->maxX) return;
    } else {
        if (q->minX>ax) return;
        if (bx>q->maxX) return;
    }
    float nx=fsub(ax,bx),ez=fsub(bz,az);          /* edge normal (ez, nx), not normalised */
    float d=fadd(fmul(ez,fsub(q->px,ax)),fmul(fsub(q->pz,az),nx));
    float ac=fmul(fsub(fmul(q->dz,ez),fmul(q->dx,nx)),q->hx);
    float al=fmul(fadd(fmul(ez,q->dx),fmul(q->dz,nx)),q->hz);
    if (!(ac>0.0f)) ac=-ac;
    if (!(al>0.0f)) al=-al;
    float r=fadd(ac,al);                          /* the rectangle must straddle the edge line: |d| <= r */
    if (0.0f>fadd(r,d)) return;
    if (fsub(d,r)>0.0f) return;
    uint32_t oa=outcode(q,va),ob=outcode(q,vb);
    if (oa&ob) return;                            /* both end points beyond the same side */
    if (flags&1u) {                               /* solid: only while no soft edge was hit */
        if (q->result&1) return;
        q->result|=2;
    } else {                                      /* soft: cancels solid hits */
        if (q->result&2) {
            q->result&=~2;if (q->out) {q->out->normal[0]=0.0f;q->out->normal[2]=0.0f;q->out->normal[1]=0.0f;}
        }
        q->result|=1;
    }
    WallQueryOut *o=q->out;
    if (!o) return;
    o->edgeFlags=flags;
    float inv=fdiv(1.0f,sqrtf(fadd(fmul(ez,ez),fmul(nx,nx))));
    if (!(flags&1u)) {                            /* soft edges: turn the normal towards the rectangle centre */
        if (fadd(fmul(ez,fsub(ax,q->px)),fmul(nx,fsub(az,q->pz)))>0.0f) {nx=-nx;ez=-ez;}
    }
    float n0=fmul(ez,inv),n2=fmul(nx,inv);
    if (flags&2u) {n0=-n0;n2=-n2;}
    o->normal[0]=fadd(o->normal[0],n0);
    o->normal[2]=fadd(o->normal[2],n2);
    o->normal[1]=0.0f;
    memcpy(o->edgeA,va,12);memcpy(o->edgeB,vb,12);
    float A[3],B[3];memcpy(A,va,12);memcpy(B,vb,12);
    clip(A,B,q,q->dx,q->dz,q->hz);clip(A,B,q,q->dz,-q->dx,q->hx);
    o->point[0]=fadd(fmul(fadd(A[0],B[0]),0.5f),q->ox);
    memcpy(&o->point[1],&q->posY,4);
    o->point[2]=fadd(fmul(fadd(A[2],B[2]),0.5f),q->oz);
}

int32_t wallQueryEnd(WallQueryState *q)
{
    if (q->out) normalise(q->out->normal);
    return q->result;
}

int32_t wallQueryNative(const uint8_t *track,uint32_t disabled,const float pos[3],WallQueryOut *out,
                        float dx,float dz,float halfX,float halfZ)
{
    wallQueryZeroNormal(out);
    if (!track||disabled) return 0;
    WallQueryState q;int32_t w[4];
    wallQueryBegin(&q,rdf(track+0x0c),rdf(track+0x10),rdf(track+0x18),pos,out,dx,dz,halfX,halfZ,w);
    const uint8_t *vbase=track+0x41c;
    for (int64_t iz=w[2];iz<=w[3];iz++) {
        for (int64_t ix=w[0];ix<=w[1];ix++) {
            int32_t cx=(int32_t)ix,cz=(int32_t)iz;
            int32_t off=rdi(track+0x1c+(((uint32_t)cz&15u)<<6)+(((uint32_t)cx&15u)<<2));
            if (!off) continue;
            uint32_t key=((uint32_t)cz<<16)|(uint32_t)cx;
            const uint8_t *node=track+off;
            for (;;) {                            /* chain: +0 next (relative), +4 key */
                if ((uint32_t)rdi(node+4)==key) break;
                int32_t next=rdi(node);
                if (!next) {node=0;break;}
                node+=next;
            }
            if (!node) continue;
            const uint8_t *e=node+24+8*(int64_t)rdi(node+8);
            for (int pass=0;pass<2;pass++) {
                for (int32_t n=rdi(node+12+4*pass);n>0;n--,e+=8) {
                    uint16_t a,b;uint32_t fl;memcpy(&a,e,2);memcpy(&b,e+2,2);memcpy(&fl,e+4,4);
                    wallQueryEdge(&q,vbase+12*(uint32_t)a,vbase+12*(uint32_t)b,fl);
                }
            }
        }
    }
    return wallQueryEnd(&q);
}
