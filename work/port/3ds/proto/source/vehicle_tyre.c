#include "vehicle_tyre.h"
#include "vehicle_drive.h"
#include "vehicle_orient.h"
#include <math.h>
#include <limits.h>
#include <string.h>
/* Every float operation here is one SH-4 instruction: a multiply is rounded before the following add (FMAC), so the
 * compiler must never fuse them. */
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
static void wru(uint8_t *p,int o,uint32_t v){memcpy(p+o,&v,4);}
#define CF(o) rdf(car,o)
#define CSET(o,v) wrf(car,o,v)
#define WF(o) rdf(w,o)
#define WSET(o,v) wrf(w,o,v)
#define OF(o) rdf(out,o)
#define OSET(o,v) wrf(out,o,v)

static float constf(uint32_t b){float f;memcpy(&f,&b,4);return f;}
static uint32_t bitsf(float f){uint32_t b;memcpy(&b,&f,4);return b;}

/* ---------------------------------------------------------------- libm cores (bit exact copies of the game's)
 * Tables at 0x8c109a7c.. (exp numerator / denominator, 7 coefficients each) and 0x8c109ac0.. (log, 8 coefficients). */
static const uint32_t EXP_P[7]={0x35a9c374,0x385ee4ec,0x3a8b5575,0x3c5104f8,0x3dc3f6bf,0x3ed79043,0x3f579042};   /* 0x8c109a7c */
static const uint32_t EXP_Q[7]={0x35a9c374,0xb85ee4ec,0x3a8b5575,0xbc5104f8,0x3dc3f6bf,0xbed79043,0x3f579042};   /* 0x8c109a98 */
static const uint32_t LOG_T[8]={0x3e078d63,0x3e1d920a,0x3e3a2e64,0x3e638e39,0x3e924925,0x3ecccccd,0x3f2aaaab,0x40000000}; /* 0x8c109ac0 */
#define K_LOG2E constf(0x3fb8aa3c)   /* 0x8c109ab4 */
#define K_SQRT2 constf(0x3fb504f4)   /* 0x8c109ab8 */
#define K_NSQRT2 constf(0xbfb504f4)  /* 0x8c109abc */
#define K_LN2 constf(0x3f317218)     /* 0x8c109b34 */
#define K_QNAN constf(0x7f800001)    /* 0x8c109b04 */
#define K_INF constf(0x7f800000)

/* 0x8c0ed2b0: x * 2^n by editing the exponent field. Denormal inputs flush to a signed zero, over/underflow gives
 * signed infinity (n >= 0) or signed zero (n < 0); there is no gradual underflow. */
static float scale2(float x,int32_t n)
{
    uint32_t b=bitsf(x);uint32_t e=b&0x7f800000u;
    if (e==0x7f800000u) {
        if (b&0x7fffffu) return K_QNAN;
        return (b&0x80000000u)?-K_INF:K_INF;
    }
    if (e==0u) return (b&0x80000000u)?-0.0f:0.0f;
    int32_t ne=(int32_t)(e>>23)+n;
    if (ne<=0 || ne>=255) {
        if (n<0) return (b&0x80000000u)?-0.0f:0.0f;
        return (b&0x80000000u)?-K_INF:K_INF;
    }
    return constf((b&0x80000000u)|((uint32_t)ne<<23)|(b&0x7fffffu));
}
static int32_t ftrc(float v)
{
    if (v!=v) return INT_MIN;
    if (v>=2147483648.0f) return INT_MAX;
    if (v<=-2147483648.0f) return INT_MIN;
    return (int32_t)v;
}
/* 0x8c0eb958 (0x8c0df234 wrapper adds only errno). */
float vehicleExpf(float x)
{
    uint32_t b=bitsf(x);
    int neg=(int32_t)b<0;
    if (x!=x) return K_QNAN;
    if (x==0.0f) return 1.0f;
    if ((int32_t)((b&0x7f800000u)>>23)-127>=15) return neg?0.0f:K_INF;
    float y=x*K_LOG2E;
    float nf=y;
    if ((bitsf(y)&0x7f800000u)<0x4b000000u) nf=(float)ftrc(y);
    nf=constf(bitsf(nf)|(bitsf(y)&0x80000000u));
    float f=y-nf;
    int32_t n=ftrc(nf);
    if ((int32_t)((bitsf(f)&0x7f800000u)>>23)-127>=-1) {
        if (!(bitsf(f)&0x80000000u)) {f=-1.0f+f;n+=1;}
        else {f=1.0f+f;n-=1;}
    }
    float z=K_LN2*f;
    float acc=constf(EXP_P[0]);
    for (int k=1;k<7;k++){float t=z*acc;acc=constf(EXP_P[k])+t;}
    float acc2=constf(EXP_Q[0]);
    for (int k=1;k<7;k++){float t=z*acc2;acc2=constf(EXP_Q[k])+t;}
    float r=acc/acc2;
    return scale2(r,n);
}
/* 0x8c0ebad0 (0x8c0df414 wrapper adds only errno). Argument reduction keeps the exponent of x and the
 * mantissa in [1,2); denormals are treated as exponent field 0 (so log of a denormal is not accurate, as in the game). */
float vehicleLogf(float x)
{
    uint32_t b=bitsf(x);
    if (x!=x) return K_QNAN;
    if (x==0.0f) return -K_INF;
    if (b&0x80000000u) return K_QNAN;
    if ((b&0x7fffffffu)==0x7f800000u) return K_INF;
    if (x==1.0f) return 0.0f;
    float m=constf((b&0x807fffffu)|0x3f800000u);
    int32_t e=(int32_t)((b&0x7f800000u)>>23)-127;
    float kf=(float)e;kf=kf+0.5f;
    float k=kf*K_LN2;
    float num=K_NSQRT2+m,den=K_SQRT2+m;
    float s=num/den;
    float s2=s*s;
    float acc=constf(LOG_T[0]);
    for (int j=1;j<8;j++){float t=s2*acc;acc=constf(LOG_T[j])+t;}
    float p=s*acc;
    return k+p;
}

/* ---------------------------------------------------------------- vector helpers (the 0x8c097xxx family) */
/* 0x8c02bfb6 FIPR with lane 3 zero. */
static float dot3(const float a[3],const float b[3])
{
    float p0=a[0]*b[0],p1=a[1]*b[1],p2=a[2]*b[2],p3=0.0f*0.0f;
    float sum=0.0f;sum=sum+p0;sum=sum+p1;sum=sum+p2;sum=sum+p3;
    return sum;
}
/* 0x8c02bfdc: normalise, no zero guard; v[2], v[1], v[0] scaled by 1/sqrt(dot). Aliasing allowed. */
static void normalize3(float o[3],const float v[3])
{
    float len=sqrtf(dot3(v,v));float inv=1.0f/len;
    float z=v[2]*inv,y=v[1]*inv,x=v[0]*inv;o[2]=z;o[1]=y;o[0]=x;
}
static void vsub(float o[3],const float a[3],const float b[3]){o[0]=a[0]-b[0];o[1]=a[1]-b[1];o[2]=a[2]-b[2];}
static void vadd(float o[3],const float a[3],const float b[3]){o[0]=a[0]+b[0];o[1]=a[1]+b[1];o[2]=a[2]+b[2];}
/* 0x8c0974a4: o = a + s*b */
static void axpy(float o[3],const float a[3],const float b[3],float s)
{
    float t0=s*b[0],t1=s*b[1],t2=s*b[2];o[0]=a[0]+t0;o[1]=a[1]+t1;o[2]=a[2]+t2;
}
static void scale3(float o[3],const float a[3],float s){o[0]=a[0]*s;o[1]=a[1]*s;o[2]=a[2]*s;}
/* 0x8c09755a */
static void cross3(float o[3],const float a[3],const float b[3])
{
    float x0=a[1]*b[2],x1=a[2]*b[1],y0=a[2]*b[0],y1=a[0]*b[2],z0=a[0]*b[1],z1=a[1]*b[0];
    o[0]=x0-x1;o[1]=y0-y1;o[2]=z0-z1;
}
/* 0x8c0975b2: o = a - b*dot(a,b); the dot is re-evaluated for each component (matters when o == a). */
static void reject3(float o[3],const float a[3],const float b[3])
{
    for (int i=0;i<3;i++){float d=dot3(a,b);float t=b[i]*d;o[i]=a[i]-t;}
}
/* 0x8c097690 local point -> world */
static void xform_point(float o[3],const float *m,const float v[3])
{
    o[0]=m[12];o[1]=m[13];o[2]=m[14];
    for (int r=0;r<3;r++){
        float t0=v[r]*m[4*r],t1=v[r]*m[4*r+1],t2=v[r]*m[4*r+2];
        o[0]=o[0]+t0;o[1]=o[1]+t1;o[2]=o[2]+t2;
    }
}
/* 0x8c097728 local direction -> world */
static void rot_dir(float o[3],const float *m,const float v[3])
{
    o[0]=m[0]*v[0];o[1]=m[1]*v[0];o[2]=m[2]*v[0];
    for (int r=1;r<3;r++){
        float t0=v[r]*m[4*r],t1=v[r]*m[4*r+1],t2=v[r]*m[4*r+2];
        o[0]=o[0]+t0;o[1]=o[1]+t1;o[2]=o[2]+t2;
    }
}
/* 0x8c0977a4 world -> local */
static void to_local(float o[3],const float *m,const float v[3]){o[0]=dot3(m,v);o[1]=dot3(m+4,v);o[2]=dot3(m+8,v);}

/* FSCA: low 16 bits of FPUL as a fraction of a turn; (2pi*frac)/65536 in float, sin/cos of that. */
static void fsca(int32_t fpul,float *s,float *c)
{
    float a=(float)(uint32_t)(fpul&0xffff);
    a=constf(0x40c90fdb)*a;a=a/65536.0f;
    *s=(float)sin((double)a);*c=(float)cos((double)a);
}
static float speedXZ(const uint8_t *car)
{
    float v[3];v[0]=CF(0x40);v[1]=0.0f;v[2]=CF(0x48);
    if (v[0]==0.0f && v[2]==0.0f) return 0.0f;
    return vehicleLength3(v);
}
static int isDriven(const uint8_t *car,int idx)
{
    int32_t t=rdi(car,0x3dc);
    if (t==1) return idx<2;
    if (t==2) return idx>=2;
    return 1;
}

void vehicleTyreDefaultTuning(VehicleTyreTuning *t)
{
#define VEHICLE_TYRE_SET_f(n,d) t->n=constf(d);
#define VEHICLE_TYRE_SET_i(n,d) t->n=(int32_t)(d);
#define X(ty,n,a,d) VEHICLE_TYRE_SET_##ty(n,d)
    VEHICLE_TYRE_TUNING_FIELDS(X)
#undef X
    t->gripTable[0]=1.0f;t->gripTable[1]=constf(0x3f75c28f);t->gripTable[2]=constf(0x3f6b851f);
    t->gripTable[3]=constf(0x3f6147ae);t->gripTable[4]=constf(0x3f570a3d);t->gripTable[5]=constf(0x3f4ccccd);
}

/* ---------------------------------------------------------------- 0x8c0e054c */
void vehicleTyreWheel(uint8_t *out,uint8_t *car,int idx,const VehicleTyreWorld *world)
{
    VehicleTyreTuning deflt;
    const VehicleTyreTuning *T=world->tune;
    if (!T) {vehicleTyreDefaultTuning(&deflt);T=&deflt;}
    uint8_t *w=car+0x5c+0x6c*idx;
    float M[16];memcpy(M,car,sizeof M);
    float G=world->tickRate;
    const int rear=(idx&2)!=0;

    float Fy=0,Vf,Ksteer,cosd,A,sind,Ftot,Vs,share30,Lsave,split44,B,invV,invRadius;
    int32_t lockflag=0;float skidHi=0,skidLo=0;
    float Nw[3]={0,0,0},Nl[3],D[3],S[3],Vl[3],dP[3],Pw[3],r[3],Fr[3]={0,0,0},F8c[3],F80[3],Fw[3],Tq[3];
    float fr12,L,rem;

    /* 1. hub position and per-tick hub velocity in the car frame */
    float lat=(idx&1)?CF(0x3b8):-CF(0x3b8);
    float zl=rear?CF(0x3c0):CF(0x3bc);
    r[0]=lat;r[1]=0.0f;r[2]=zl;
    xform_point(Pw,M,r);
    {
        float prev[3];memcpy(prev,w+0x38,12);
        vsub(dP,Pw,prev);
        memcpy(w+0x38,Pw,12);
    }
    {int16_t m1=-1;memcpy(w+0x5c,&m1,2);}
    to_local(Vl,M,dP);

    /* 2. ground probe -> compression (the probe result is an input) */
    float h14;
    if (world->trackLoaded) {
        float pp[3]={Pw[0],Pw[1],Pw[2]};
        const VehicleGroundSample *g=world->ground;
        Nw[0]=g->normal[0];Nw[1]=g->normal[1];Nw[2]=g->normal[2];
        wru(out,4*idx,g->rgb);
        {uint16_t s16=(uint16_t)g->surf;memcpy(w+0x5c,&s16,2);}
        float h=g->height;
        h14=h+WF(0x54);
        {float bn=vehicleBumpHeight(pp);h14=h14-bn;}
        if (-9000.0f>h14) {
            h14=WF(8)+Pw[1];wri(out,0x48,1);wru(out,4*idx,rdu(car,0x3d0));
            Nw[0]=0.0f;Nw[1]=1.0f;Nw[2]=0.0f;
        } else WSET(0x48,h14-WF(0x54));
    } else h14=0.0f;
    WSET(0x0c,WF(8));
    h14=h14-Pw[1];WSET(8,h14);
    if (WF(0x10)>WF(8)) {WSET(8,WF(0x10));{int16_t m1=-1;memcpy(w+0x5c,&m1,2);}}
    r[1]=WF(8)-WF(0x54);
    to_local(Nl,M,Nw);

    /* 3. spring/damper -> normal load */
    float Xax=rear?CF(0x3c8):CF(0x3c4);
    float Fs;
    {
        VehicleDrive vd;memset(&vd,0,sizeof vd);
        vd.damperScale=CF(0x2c4);vd.springScale=CF(0x2c8);
        VehicleWheelSpring vw;vw.springRate=WF(0);vw.damperRate=WF(4);vw.position=WF(8);vw.previous=WF(0x0c);
        Fs=vehicleSpringForce(&vd,&vw,Xax);
    }
    float msc=CF(0x28c)/1000.0f;
    Fr[0]=0;Fr[2]=0;Fr[1]=Fs*msc;
    int drv=isDriven(car,idx);
    if (drv && WF(0)*0.02f>Fr[1]) wri(out,0x4c,0);
    L=dot3(Nl,Fr);if (0.0f>L) L=0.0f;
    scale3(Fr,Nl,L);

    float g5=constf(0xc11cf5c3);                       /* -9.81 */
    if (T->loadMode) {
        float len=CF(0x3bc)-CF(0x3c0);
        float f4=(rear?CF(0x3c0):CF(0x3bc))/len;f4=f4/2.0f;if (0.0f>f4) f4=-f4;
        float f3=WF(0x2c)/f4;L=L*f3;
    } else {
        float zax=rear?CF(0x3c0):CF(0x3bc);
        float f4=zax*CF(0x28c);f4=f4/(CF(0x3bc)-CF(0x3c0));f4=f4*2.0f;if (0.0f>f4) f4=-f4;
        float f2=g5/(G*G);float f3=WF(0x2c)*f2;L=f3*f4;if (0.0f>L) L=-L;
    }
    float Sg=world->loadScale;
    {
        float f2=T->loadCap*WF(0x2c);float f5=g5/(G*G);
        L=L*Sg;f2=f2*f5;f2=f2*CF(0x28c);f2=f2*0.25f;float cap=-f2;cap=cap*Sg;if (L>cap) L=cap;
    }
    {
        float k=T->loadLowpass;float t=k*WF(0x44);L=L+t;L=L/(k+1.0f);WSET(0x44,L);
    }
    if (L>1e-5f) {
        float ref=(idx>=2)?OF(0x34):OF(0x30);
        float sp=T->loadSpread+1.0f,lo=ref/sp,hi=ref*sp;
        {float t=T->loadRefBlend*(ref-L);L=L+t;}
        if (lo>L) L=lo;
        if (L>hi) L=hi;
    }
    {
        int32_t cnd=world->gripCondition;
        if (cnd) {
            /* 0x8c02fb40 is a signed REMAINDER (r1 % r0), not a divide: the table index is gripCondition % 6. Negative
             * remainders would read the words below the table (-1 = gripScale, -3 = loadCap); not reachable for the
             * game's non-negative condition and not modelled beyond those two. */
            int32_t gi=cnd%6;float tg=(gi>=0)?T->gripTable[gi]:(gi==-1?T->gripScale:(gi==-3?T->loadCap:1.0f));
            L=L*tg;L=L*T->gripScale;
        }
    }
    skidHi=0;skidLo=0;if (0.0f>L) L=0.0f;

    /* 4. tyre frame */
    float ang=WF(0x1c);
    if (idx<2) {
        ang=ang+OF(0x38);if (ang>1.0f) ang=1.0f;if (-1.0f>ang) ang=-1.0f;
        if (T->steerWriteBack) WSET(0x1c,ang);
    }
    fsca(ftrc(ang*constf(0x4622f8e0)),&sind,&cosd);   /* 10430.2188 */
    D[0]=sind;D[1]=0.0f;D[2]=cosd;
    normalize3(Nl,Nl);
    reject3(D,D,Nl);normalize3(D,D);
    cross3(S,D,Nl);
    Vs=dot3(Vl,S);Vf=dot3(Vl,D);
    {float q=Vf*Vf;float q2=Vs*Vs;q=q+q2;q=q+1e-5f;invV=1.0f/sqrtf(q);}
    CSET(0x2f4+4*idx,Vf);
    int32_t flagS=rdi(car,0x2d4);
    {
        float pB=CF(0x328);
        if (pB>0.01f) CSET(0x328,vehicleExpf(T->pedalBExp*vehicleLogf(pB)));else CSET(0x328,0.0f);
        if (T->pedalBMin>CF(0x328)) flagS=1;
    }
    {
        float m;
        if (idx<2) m=OF(0x40);
        else {float f2=1.0f-T->rearLoadHalf;float f1=T->rearLoadK*f2;float t=CF(0x328)*f1;m=1.0f+t;}
        L=L*m;
    }
    fr12=WF(0x30);
    {
        float Vc=speedXZ(car);if (0.0f>Vc) Vc=0.0f;
        float u=1609.3f/(G*3600.0f),v30=u*30.0f;if (Vc>v30) Vc=v30;
        float one=T->one;
        float f2=CF(0x2dc)-one;Vc=Vc+(-0.0f);v30=v30+(-0.0f);f2=f2*Vc;f2=f2/v30;CSET(0x3b0,one+f2);
    }
    A=CF(0x2c0);B=CF(0x2b8);
    if (rdi(car,0x418)==0) {A=A*T->aiScaleA;B=B*T->aiScaleB;}
    lockflag=0;split44=0;share30=0;Lsave=0;rem=0;Ftot=0;

    if (rdi(car,0x314)!=-1) {
        const float mph=1609.3f/(G*3600.0f);
        float v20=T->mph20*mph,v40=mph*T->mph40;
        if (idx>=2 && (car[0x32c]==0)) {
            float Vc=speedXZ(car);
            int32_t mdl=rdi(car,0x2d8);
            if (mdl==1) {
                float prev=CF(0x290);
                if (prev>Vc) {
                    float f4=Vc;if (v20>f4) f4=v20;if (f4>v40) f4=v40;
                    float f10=1.0f-T->stiffMin;
                    float f9=(f4-v20)*f10;f9=f9/(v40-v20);f9=f9+T->stiffMin;
                    float f8=(-CF(0x324))+1.0f;
                    float t=f9*f8;fr12=fr12*t;
                }
                CSET(0x290,Vc);
            } else if (mdl==2) {
                float f4=Vc,f8=1.0f;if (v20>f4) f4=v20;if (f4>v40) f4=v40;
                float f10=f4-v20,f6=1.0f-A,f7=v40-v20;int32_t Q1=T->stiffVariant;
                if (Q1==1) {
                    if (CF(0x290)>CF(0x324)) {float t=(-CF(0x290))+CF(0x324);t=t+1.0f;t=f6*t;t=t/1.0f;f8=A+t;}
                    if (CF(0x324)>CF(0x294)) {f8=A;float t=(-CF(0x324))+CF(0x294);t=t+1.0f;t=f6*t;t=t/1.0f;f8=f8+t;}
                    f8=f8+(-1.0f);f8=f8*f10;f8=f8/f7;fr12=fr12*(f8+1.0f);
                } else if (Q1==2 && CF(0x324)!=1.0f) {
                    float p=CF(0x324)+(-0.0f);
                    float t=f6*p;t=t/1.0f;t=t+A;float f1=1.0f-t;f1=f1*f10;f1=f1/f7;
                    float f4b=1.0f-f1;f4b=f4b*f4b;fr12=fr12*f4b;
                }
            } else {
                float f4=Vc,f8=v40,f7=1.0f;if (v20>f4) f4=v20;if (f4>f8) f4=f8;
                float f6=T->stiffMin;
                if (CF(0x290)>CF(0x324)) {float t=(-CF(0x290))+CF(0x324);t=t+1.0f;float u=1.0f-f6;u=u*t;u=u/1.0f;f7=f6+u;}
                if (CF(0x324)>CF(0x294)) {f7=f6;float t=(-CF(0x324))+CF(0x294);t=t+1.0f;float u=1.0f-f6;u=u*t;u=u/1.0f;f7=f7+u;}
                float f=f7+(-1.0f);f=f*(f4-v20);f=f/(f8-v20);fr12=fr12*(f+1.0f);
            }
        }
        if (idx==0) {
            float f4=(CF(0x324)-CF(0x3fc))*T->throttleAccumGain;
            if (0.0f>f4) f4=0.0f;
            if (f4>1.0f) f4=1.0f;
            {float t=CF(0x324)*f4;CSET(0x400,CF(0x400)+t);}
            if (CF(0x400)>1.0f) CSET(0x400,1.0f);
        }
        if (isDriven(car,idx) && idx>=2) {
            float f4=CF(0x400)*3.0f;if (f4>1.0f) f4=1.0f;else if (0.0f>f4) f4=0.0f;
            float f3=1.0f-f4;{float t=T->throttleAccumMix*f3;f4=f4+t;}
            float t=(1.0f-B)*f4;t=t*CF(0x324);float q=(-t)+1.0f;
            float rcp=1.0f/q;L=L*q;fr12=fr12*rcp;
        }
    }
    /* 5. lateral force */
    {
        float f4=-(Vs*fr12);int32_t M2=T->lateralVariant;
        if (M2==1) f4=f4*L;else if (M2==2) {float t=CF(0x28c)*WF(0x2c);t=L/t;f4=f4*t;}
        f4=f4*T->lateralGain;Fy=f4;fr12=0.0f;
    }
    if (idx<2 && T->dragEnable && !isDriven(car,idx)) {
        float f5=-(OF(0x3c)/T->steerDrag)+1.0f;if (0.0f>f5) f5=0.0f;
        float P=CF(0x324)*f5;float sn=sind;
        {float t=cosd*P;t=t-P;Fy=Fy*(1.0f+t);}
        if (T->dragSignFlag&1) sn=-sn;
        float t=((Fy*sn)/cosd)*P;fr12=fr12+(-t);
    }
    fr12=fr12*T->flongScale;Fy=Fy*T->fyScale;
    invRadius=1.0f/WF(0x54);WSET(0x24,-(Vf*invRadius));

    /* 6. brake / hold */
    if (!(CF(0x210)==0.0f && car[0x32c]==0)) {
        float st=CF(0x320);float LS=L/Sg;if (0.0f>st) st=-st;
        float p=0.0f;
        if (st>1e-5f) p=vehicleExpf(T->steerFactorExp*vehicleLogf(st));
        {float t=T->steerFactorGain*p;Ksteer=1.0f-t;}
        float zero58=0.0f;float lam=0.0f;
        float Fb;
        if (car[0x32c]==0) {
            float f2=CF(0x210)*Ksteer;f2=f2*CF(idx>=2?0x288:0x284);Fb=f2*(CF(0x28c)/1000.0f);
        } else {
            float Vc=speedXZ(car);float mph2=1609.3f/(G*3600.0f);
            CSET(0x3f8,CF(0x3f8)+0.2f);if (CF(0x3f8)>1.0f) CSET(0x3f8,1.0f);
            float v60=mph2*60.0f,v30=mph2*30.0f;float f4=Vc;if (v30>f4) f4=v30;if (f4>v60) f4=v60;
            f4=f4-v30;v60=v60-v30;
            float c27=CF(0x27c),c28=CF(0x280);
            float f2;{float t=c28-c27;t=t*f4;t=t/v60;f2=c27+t;}
            Fb=f2*(CF(0x28c)/1000.0f);
            float f1;
            if (idx<2) f1=CF(0x2b0)*Ksteer;else {f1=CF(0x2b0)*Ksteer;f1=(-f1)+1.0f;}
            Fb=Fb*f1;
            if (idx>=2) {lam=T->lockBase+1e-6f;lockflag=1;WSET(0x24,0.0f);}
            float lim=LS*CF(0x2a0);if (idx>=2) lim=lim*(T->lockOverload+1.0f);
            if (Fb>lim) Fb=lim;
            if (idx>=2) {float f5=(-CF(0x2a4))+1.0f;float f3=LS*f5;L=L*f5;LS=f3;}
        }
        float ws=CF(0x48)*CF(0x48);{float t=CF(0x40)*CF(0x40);ws=t+ws;}ws=ws*1000.0f;if (ws>1.0f) ws=1.0f;
        Fb=Fb*ws;
        if (car[0x32c]==0) {
            if (flagS) {float cf=rdi(car,0x2d4)?CF(0x29c):CF(0x298);float f6=LS*(cf*Ksteer);if (Fb>f6) Fb=f6;}
            else {
                float f5=LS*(CF(0x298)*Ksteer);
                if (Fb>f5) {Fb=f5;lam=1.0f;WSET(0x24,0.0f);lockflag=1;}
            }
        }
        float f4=invV*Fb;float aVf=(Vf>0.0f)?Vf:-Vf;
        if (T->brakeAbs) {float f3=invV*aVf;f4=f4*f3;}
        {float t=Vs*lam;t=t*f4;Fy=Fy-t;}
        {float t=Vf*f4;fr12=fr12-t;}
        if (CF(0x210)==1.0f) skidLo=WF(0x68)*1.0f;
        int skipRest=0;
        if (lam>0.0f) {WSET(0x24,0.0f);skidHi=skidLo=((0.0f>fr12)?-fr12:fr12)/4.0f;}
        if (CF(0x210)==1.0f && flagS==0 && (car[0x32c]==0 || idx<2) && lam>0.5f) {
            WSET(0x24,0.0f);skidHi=skidLo=((0.0f>fr12)?-fr12:fr12)/4.0f;skipRest=1;
        }
        if (!skipRest) {
            if (CF(0x328)!=0.0f) {float t=zero58*T->brakeSpinGain;WSET(0x68,WF(0x68)+t);}
            if (WF(0x68)>1.0f) WSET(0x68,1.0f);
        }
    }
    WSET(0x68,WF(0x68)*T->brakeDecay);
    Lsave=L;split44=0;share30=0;
    if (isDriven(car,idx)) {float t=0.5f*L;OSET(0x2c,OF(0x2c)+t);}
    if (car[0x32c] && rdi(car,0x3dc)!=1) CSET(0x310,0.0f);
    if (isDriven(car,idx) && !(idx>=2 && car[0x32c])) {
        float f3=(idx<2)?OF(0x44):(-OF(0x44))+1.0f;share30=f3*(CF(0x310)/2.0f);
    }
    if (!car[0x32c] || rdi(car,0x3dc)==1) fr12=fr12+share30;else share30=0.0f;
    if (isDriven(car,idx) && !car[0x32c]) {
        float c58=CF(0x58);float f2=c58*T->wheelspinGain,f4=(-c58)+1.0f;f2=(-f2)+1.0f;
        L=L*f2;Lsave=Lsave*f4;
        if (T->ellipseVariant!=1) {fr12=fr12-share30;split44=share30;}
    }
    if (rdi(car,0x314)<0) {float f3=split44;split44=0.0f;fr12=fr12+f3;}
    /* 7. friction ellipse */
    {float q=fr12*fr12;float q2=Fy*Fy;q=q+q2;Ftot=sqrtf(q)+1e-5f;}
    {float t=T->slipLow*L;if (Ftot>t) skidLo=1.0f;}
    {float t=T->slipHigh*L;if (Ftot>t) skidHi=1.0f;}
    {
        float g=vehicleSoftClamp(Ftot/L,T->ellipseA,T->ellipseW);
        float k=g*(L/Ftot);fr12=fr12*k;Fy=Fy*k;fr12=fr12+split44;
    }
    if ((fr12>L || (-L)>fr12) && !lockflag) WSET(0x24,-(fr12*invRadius));
    if (T->ellipseEnable>0.001f) {
        {float t=L*L;float t2=fr12*fr12;rem=t-t2;}
        float a=fr12;if (0.0f>a) a=-a;
        {float t=T->slipLow*L;if (a>t) skidLo=1.0f;}
        {float t=T->slipHigh*L;if (a>t) skidHi=1.0f;}
        fr12=vehicleSoftLimit(fr12,Lsave,T->lonA,T->lonW);
        if (1e-5f>rem) Fy=0.0f;
        else {
            float cap=sqrtf(rem);float b=Fy;if (0.0f>b) b=-b;
            {float t=T->slipLow*cap;if (b>t) skidLo=1.0f;}
            {float t=T->slipHigh*cap;if (b>t) skidHi=1.0f;}
            if (T->ellipseVariant!=2) Fy=vehicleSoftLimit(Fy,cap,T->ellipseA,T->ellipseW);
        }
    }
    /* 8. force and torque accumulation */
    F8c[0]=Fr[0];F8c[1]=Fr[1];F8c[2]=Fr[2];
    float tilt;
    {
        float c=dot3(M+4,Nl);int32_t n=T->tiltExp;
        if (n==0) tilt=1.0f;else {tilt=c;for (int32_t i=0;i<n;i++) tilt=tilt*tilt;}
    }
    {float t=T->fyGain*Fy;axpy(F8c,F8c,S,t*tilt);axpy(F8c,F8c,D,fr12*tilt);}
    axpy(Fr,Fr,S,Fy);axpy(Fr,Fr,D,fr12);
    if (WF(0)*0.02f>Fr[1]) Fr[1]=-(T->lowLoadForce*CF(0x28c));
    rot_dir(Fw,M,Fr);
    {float o3[3];memcpy(o3,out+0x20,12);vadd(o3,o3,Fw);memcpy(out+0x20,o3,12);}
    F80[0]=F8c[0];F80[1]=F8c[1]*T->torqueScaleY;F80[2]=F8c[2];
    cross3(Tq,F80,r);Tq[0]=Tq[0]*T->torqueScaleX;
    {float o3[3];memcpy(o3,out+0x14,12);axpy(o3,o3,Tq,1.0f);memcpy(out+0x14,o3,12);}
    {
        int16_t s16;memcpy(&s16,w+0x5c,2);
        if (s16==-1) {
            F80[0]=0;F80[1]=T->airTorque;F80[2]=0;
            cross3(Tq,F80,r);
            {float o3[3];memcpy(o3,out+0x14,12);vadd(o3,o3,Tq);memcpy(out+0x14,o3,12);}
            rot_dir(Fw,M,Fr);
            {float o3[3];memcpy(o3,out+0x20,12);vadd(o3,o3,Fw);memcpy(out+0x20,o3,12);}
        }
    }
    fr12=fr12*r[2];
    {float t=(T->pitchTorque+(-1.0f))*fr12;OSET(0x14,OF(0x14)+t);}
    {float t=WF(0x4c)*0.6f;t=t+0.4f*skidHi;WSET(0x4c,t);}
    {float t=WF(0x50)*0.6f;t=t+0.4f*skidLo;WSET(0x50,t);}
    WSET(0x20,WF(0x20)+WF(0x24));
    if (WF(0x20)>62.8318558f) WSET(0x20,WF(0x20)-62.8318558f);
    else if (-62.8318558f>WF(0x20)) WSET(0x20,WF(0x20)+62.8318558f);
}
