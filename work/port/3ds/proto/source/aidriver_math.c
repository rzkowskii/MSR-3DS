/* Bit-exact port of the retail single-precision maths used by the AI driver code.
 * Source: SH-4 disassembly of MSR.BIN (load 0x8c010000). Constants are the IEEE words of the
 * library tables at 0x8c109a2c (cos kernel), 0x8c109a48 (sin kernel), 0x8c109cd8 (atan kernel)
 * and 0x8c109b04..0x8c109bac. FMAC is written as a separate multiply and add. */
#include "aidriver_math.h"
#include <string.h>

int32_t aiMsrErrno;

static uint32_t W(float f){uint32_t u;memcpy(&u,&f,4);return u;}
static float F(uint32_t u){float f;memcpy(&f,&u,4);return f;}

#define K_NAN    0x7f800001u
#define K_ZERO   0x00000000u
#define K_ONE    0x3f800000u
#define K_PI     0x40490fdcu
#define K_NPI    0xc0490fdcu
#define K_HALFPI 0x3fc90fdbu
#define K_QPI    0x3f490fdbu
#define K_NQPI   0xbf490fdbu

static const uint32_t COS_T[7]={0x310f74c3u,0xb493f27cu,0x37d00d01u,0xbab60b62u,0x3d2aaaacu,0xbf000000u,0x3f800000u};
static const uint32_t SIN_T[7]={0x2f309046u,0xb2d73229u,0x3638ef1eu,0xb9500d02u,0x3c088889u,0xbe2aaaacu,0x3f800000u};
static const uint32_t ATAN_T[6]={0xbdba2de9u,0x3de38e39u,0xbe124925u,0x3e4ccccdu,0xbeaaaaabu,0x3f800000u};

static float fmac(float fr0,float m,float n){float p=fr0*m;return n+p;}

/* FTRC without C undefined behaviour: out-of-range values saturate (sign of the input), NaN
 * gives INT32_MIN. Only the in-range behaviour is checked against the oracle. */
int32_t aiMsrFtrc(float f){
    if(f!=f)return INT32_MIN;
    if(f>=2147483648.0f)return INT32_MAX;
    if(f<-2147483648.0f)return INT32_MIN;
    return (int32_t)f;
}

/* 0x8c0eb30c: even polynomial in x*x, 7 coefficients. */
static float cosKernel(float x){
    float x2=x*x,p=F(COS_T[0]);
    for(int i=1;i<7;i++)p=fmac(x2,p,F(COS_T[i]));
    return p;
}
/* 0x8c0eb32c: x * polynomial in x*x, 7 coefficients. */
static float sinKernel(float x){
    float x2=x*x,p=F(SIN_T[0]);
    for(int i=1;i<7;i++)p=fmac(x2,p,F(SIN_T[i]));
    return x*p;
}
/* 0x8c0edc38: x * polynomial in x*x, 6 coefficients. */
static float atanKernel(float x){
    float x2=x*x,p=F(ATAN_T[0]);
    for(int i=1;i<6;i++)p=fmac(x2,p,F(ATAN_T[i]));
    return x*p;
}

/* 0x8c0eb864: r = x - trunc(|x|/|y|)*|y| with the sign of x; *q = the truncated quotient. */
float aiMsrRemQuo(float x,float y,int32_t *quotient){
    uint32_t bx=W(x),by=W(y);
    if((bx&0x7f800000u)==0x7f800000u||((by&0x7f800000u)==0x7f800000u&&(by&0x7fffffu))||y==0.0f){
        *quotient=0;return F(K_NAN);
    }
    if((by&0x7f800000u)==0x7f800000u){*quotient=0;return x;}
    uint32_t sign=bx&0x80000000u;
    float ax=F(bx&0x7fffffffu),ay=F(by&0x7fffffffu);
    float t=ax/ay;
    uint32_t bt=W(t),tsign=bt&0x80000000u;
    if((bt&0x7f800000u)<0x4b000000u)t=(float)(int32_t)t;
    t=F(W(t)|tsign);
    float tq=t;
    if(t>F(0x4f000000u))tq=t+F(0xcf800000u);
    *quotient=aiMsrFtrc(tq);
    float r=ax-t*ay;
    return F(W(r)|sign);
}

static void wrapperErrno(float r){
    uint32_t b=W(r);
    if((b&0x7f800000u)==0x7f800000u)aiMsrErrno=(b&0x7fffffu)?0x44d:0x44c;
}

/* 0x8c0ec580 */
float aiMsrFmod(float x,float y){int32_t q;float r=aiMsrRemQuo(x,y,&q);wrapperErrno(r);return r;}

static uint32_t classify(float x){
    uint32_t b=W(x),c=(int32_t)b<0?8u:0u;
    if(x==0.0f)c|=4u;
    else if((b&0x7fffffffu)==0x7f800000u)c|=2u;
    else if(x!=x)c|=1u;
    return c;
}

/* 0x8c0df044 */
static float sinCore(float x){
    uint32_t c=classify(x);int neg=0;
    if(c&3u)return F(K_NAN);
    if(c&8u){x=-x;neg=1;}
    int32_t q;float r=aiMsrRemQuo(x,F(K_QPI),&q);
    if(r>F(K_QPI))return F(K_ZERO);
    q&=7;
    if(q&1)r=F(K_NQPI)+r;
    float v;
    switch(q){
    case 0:case 7:v=sinKernel(r);break;
    case 1:case 2:v=cosKernel(r);break;
    case 3:case 4:v=-sinKernel(r);break;
    default:v=-cosKernel(r);break;
    }
    if(neg)v=-v;
    return v;
}
/* 0x8c0def3c */
static float cosCore(float x){
    uint32_t c=classify(x);
    if(c&3u)return F(K_NAN);
    if(c&8u)x=-x;
    int32_t q;float r=aiMsrRemQuo(x,F(K_QPI),&q);
    if(r>F(K_QPI))return F(K_ONE);
    q&=7;
    if(q&1)r=F(K_NQPI)+r;
    switch(q){
    case 0:case 7:return cosKernel(r);
    case 1:case 2:return -sinKernel(r);
    case 3:case 4:return -cosKernel(r);
    default:return sinKernel(r);
    }
}
float aiMsrSin(float x){float r=sinCore(x);wrapperErrno(r);return r;}
float aiMsrCos(float x){float r=cosCore(x);wrapperErrno(r);return r;}

/* 0x8c0ed2b0: scale by 2^n through the exponent field. */
float aiMsrLdexp(float x,int32_t n){
    uint32_t b=W(x),e=b&0x7f800000u,s=b&0x80000000u;
    if(e==0x7f800000u){
        if(b&0x7fffffu)return F(K_NAN);
        return s?F(0xff800000u):F(0x7f800000u);
    }
    if(!((int32_t)e>0))return s?F(0x80000000u):F(0u);
    int32_t ne=(int32_t)(e>>23)+n;
    if(ne>0&&ne<255)return F(s|((uint32_t)ne<<23)|(b&0x7fffffu));
    if(n>=0)return s?F(0xff800000u):F(0x7f800000u);
    return s?F(0x80000000u):F(0u);
}

/* 0x8c0ed0cc */
float aiMsrAtan(float x){
    uint32_t c=classify(x);
    float ax=F(W(x)&0x7fffffffu);
    if(c&1u)return F(K_NAN);
    int32_t e=(int32_t)((W(ax)&0x7f800000u)>>23)-127;
    int neg=(c&8u)!=0;
    if(e>=32)return neg?-F(K_HALFPI):F(K_HALFPI);
    if(c&4u)return x;
    float base,t;
    if(F(K_ONE)>ax){base=F(K_ZERO);t=ax;}
    else if(ax==F(K_ONE))return neg?-F(K_QPI):F(K_QPI);
    else{
        float den=F(K_ONE)+ax;
        base=F(K_QPI);
        t=(F(0xbf800000u)+ax)/den;
    }
    int32_t q;(void)aiMsrRemQuo(t,F(0x3e000000u),&q);
    float one=F(K_ONE),arg,v;
    switch(q){
    case 0:arg=t;break;
    case 1:case 2:{
        float num=F(0xbe800000u)+t;base=base+F(0x3e7adbb1u);
        float d=one+aiMsrLdexp(t,-2);arg=num/d;break;}
    case 3:case 4:{
        float num=F(0xbf000000u)+t;base=base+F(0x3eed6338u);
        float d=one+aiMsrLdexp(t,-1);arg=num/d;break;}
    case 5:case 6:{
        float num=t+F(0xbf400000u);float d=fmac(F(0x3f400000u),t,one);
        base=base+F(0x3f24bc7du);arg=num/d;break;}
    case 7:case 8:{
        float d=one+t;float num=F(0xbf800000u)+t;
        base=base+F(K_QPI);arg=num/d;break;}
    default:
        v=F(0x3e000000u);return neg?-v:v;
    }
    v=base+atanKernel(arg);
    return neg?-v:v;
}

/* 0x8c0eb80c and wrapper 0x8c0df1e4: atan(y/x) with a +-pi correction when x has its sign bit set. */
float aiMsrAtan2(float y,float x){
    float r=aiMsrAtan(y/x);
    if(W(x)&0x80000000u){r=((W(y)&0x80000000u)?F(K_NPI):F(K_PI))+r;if(r!=r)r=F(0x7fc00000u);} /* NaN sum: oracle model gives 0x7fc00000, the host keeps the operand payload */
    wrapperErrno(r);
    return r;
}

float aiMsrRadTo4096(float r){
    if(0.0f>r)r=r+F(0x40c90fdbu);
    return r*F(0x4422f983u);
}
float aiMsr4096ToRad(float a){
    if(a>F(0x45000000u))a=a-F(0x45800000u);
    return a*F(0x3ac90fdbu);
}
float aiMsrSqrt(float x){return __builtin_sqrtf(x);}
