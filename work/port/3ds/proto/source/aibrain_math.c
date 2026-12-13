/* Bit-exact ports of the retail single-precision exp and log used by the AI rubber band
 * (0x8c07eb00 rating power law). Source: SH-4 disassembly of MSR.BIN (load 0x8c010000).
 *   expf: wrapper 0x8c0df234 -> core 0x8c0eb958 (tables 0x8c109a7c P[7], 0x8c109a98 Q[7])
 *   logf: wrapper 0x8c0df414 -> core 0x8c0ebad0 (table 0x8c109ac0 T[8])
 * Shared constants 0x8c109ab4..0x8c109b40. FMAC is a rounded multiply then a rounded add
 * (the oracle model; build with -ffp-contract=off). */
#include "aibrain_math.h"
#include "aidriver_math.h"
#include <string.h>

static uint32_t W(float f){uint32_t u;memcpy(&u,&f,4);return u;}
static float F(uint32_t u){float f;memcpy(&f,&u,4);return f;}
static float fmac(float fr0,float m,float n){float p=fr0*m;return n+p;}

static const uint32_t EXP_P[7]={0x35a9c374u,0x385ee4ecu,0x3a8b5575u,0x3c5104f8u,0x3dc3f6bfu,0x3ed79043u,0x3f579042u};
static const uint32_t EXP_Q[7]={0x35a9c374u,0xb85ee4ecu,0x3a8b5575u,0xbc5104f8u,0x3dc3f6bfu,0xbed79043u,0x3f579042u};
static const uint32_t LOG_T[8]={0x3e078d63u,0x3e1d920au,0x3e3a2e64u,0x3e638e39u,0x3e924925u,0x3ecccccdu,0x3f2aaaabu,0x40000000u};
#define K_LOG2E 0x3fb8aa3cu  /* 0x8c109ab4 */
#define K_SQRT2 0x3fb504f4u  /* 0x8c109ab8 */
#define K_NSQRT2 0xbfb504f4u /* 0x8c109abc */
#define K_NAN   0x7f800001u  /* 0x8c109b04 */
#define K_ZERO  0x00000000u  /* 0x8c109b08 */
#define K_INF   0x7f800000u  /* 0x8c109b0c */
#define K_ONE   0x3f800000u  /* 0x8c109b10 */
#define K_HALF  0x3f000000u  /* 0x8c109b14 */
#define K_LN2   0x3f317218u  /* 0x8c109b34 */
#define K_NINF  0xff800000u  /* 0x8c109b3c */
#define K_NONE  0xbf800000u  /* 0x8c109b40 */

/* Shared classifier of both cores: 8 = sign bit, 4 = zero, 2 = infinite, 1 = NaN. */
static uint32_t classify(float x){
    uint32_t b=W(x),c=((int32_t)b<0)?8u:0u;
    if(x==0.0f)c|=4u;
    else if((b&0x7fffffffu)==0x7f800000u)c|=2u;
    else if(x!=x)c|=1u;
    return c;
}

static void wrapperErrno(float r){
    uint32_t b=W(r);
    if((b&0x7f800000u)==0x7f800000u)aiMsrErrno=(b&0x7fffffu)?0x44d:0x44c;
}

/* 0x8c0eb958 */
static float expCore(float x){
    uint32_t c=classify(x);
    if(c&1u)return F(K_NAN);
    if(c&4u)return F(K_ONE);
    int32_t e=(int32_t)((W(x)&0x7f800000u)>>23)-127;
    if(e>=15)return (c&8u)?F(K_ZERO):F(K_INF);
    float t=x*F(K_LOG2E);
    uint32_t tb=W(t),sign=tb&0x80000000u;
    float ip=t;
    if((int32_t)(tb&0x7f800000u)<0x4b000000)ip=(float)aiMsrFtrc(t);
    ip=F(W(ip)|sign);
    float fr=t-ip;
    int32_t n=aiMsrFtrc(ip);
    int32_t fe=(int32_t)((W(fr)&0x7f800000u)>>23)-127;
    if(fe>=-1){
        if(W(fr)&0x80000000u){fr=F(K_ONE)+fr;n=n-1;}   /* fadd fr3,fr2: @r7 + frac */
        else{fr=F(K_NONE)+fr;n=n+1;}
    }
    float y=fr*F(K_LN2);
    float p=F(EXP_P[0]),q=F(EXP_Q[0]);
    for(int i=1;i<7;i++)p=fmac(y,p,F(EXP_P[i]));
    for(int i=1;i<7;i++)q=fmac(y,q,F(EXP_Q[i]));
    return aiMsrLdexp(p/q,n);
}

/* 0x8c0ebad0 */
static float logCore(float x){
    uint32_t c=classify(x);
    if(c&1u)return F(K_NAN);
    if(c&4u)return F(K_NINF);
    if(c&8u)return F(K_NAN);
    if(c&2u)return F(K_INF);
    if(x==F(K_ONE))return F(K_ZERO);
    uint32_t b=W(x);
    float m=F((b&0x807fffffu)|0x3f800000u);
    int32_t e=(int32_t)((b&0x7f800000u)>>23)-127;
    float hi=((float)e+F(K_HALF))*F(K_LN2);
    float num=F(K_NSQRT2)+m;
    float den=F(K_SQRT2)+m;
    float s=num/den;
    float s2=s*s;
    float p=F(LOG_T[0]);
    for(int i=1;i<8;i++)p=fmac(s2,p,F(LOG_T[i]));
    return hi+s*p;
}

float aiMsrExp(float x){float r=expCore(x);wrapperErrno(r);return r;}
float aiMsrLog(float x){float r=logCore(x);wrapperErrno(r);return r;}
