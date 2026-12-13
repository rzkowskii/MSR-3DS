/* Bit-exact port of the retail single-precision sin/cos used by the scene world-light setters.
 * Lane r2-lighting. Clean-room, written from the SH-4 disassembly of MSR.BIN (Dreamcast USA Rev A):
 *   0x8c0df044 sin core          0x8c0def3c cos core
 *   0x8c0eb864 octant reducer (fmod-like: remainder of |x| by pi/4 and the truncated quotient)
 *   0x8c0eb32c sin kernel        0x8c0eb30c cos kernel (7 coefficient Horner in t*t)
 *   0x8c099b14 / 0x8c099998 wrappers (sin / cos): call the core, then set errno 0x44c / 0x44d on a non-finite result.
 * Verified against the SH-4 p-code oracle by tools/trig_oracle.py (bit-exact compare, not against libm).
 * Compile with -ffp-contract=off: every FMAC is a rounded multiply followed by a rounded add. */
#include <stdint.h>
#include <string.h>
#include "msr_trig.h"

static uint32_t bits(float f){uint32_t u;memcpy(&u,&f,4);return u;}
static float fromBits(uint32_t u){float f;memcpy(&f,&u,4);return f;}

static const float PI4=0.78539818525314331f;      /* 0x8c109b30 = 0x3f490fdb */
/* 0x8c109a2c: cos coefficients, 0x8c109a48: sin coefficients (Horner order, highest first). */
static const uint32_t COS_C[7]={0x310f74c3,0xb493f27c,0x37d00d01,0xbab60b62,0x3d2aaaac,0xbf000000,0x3f800000};
static const uint32_t SIN_C[7]={0x2f309046,0xb2d73229,0x3638ef1e,0xb9500d02,0x3c088889,0xbe2aaaac,0x3f800000};

/* ftrc: truncate toward zero, saturating like the SH-4 (NaN not reachable here). */
static int32_t ftrc(float f)
{
    if (f>=2147483648.0f) return 0x7fffffff;
    if (f<=-2147483648.0f) return (int32_t)0x80000000;
    return (int32_t)f;
}

/* 0x8c0eb30c */
static float cosKernel(float t)
{
    volatile float t2=t*t;
    float h=fromBits(COS_C[0]);
    for (int i=1;i<7;i++){volatile float m=t2*h;h=m+fromBits(COS_C[i]);}
    return h;
}
/* 0x8c0eb32c */
static float sinKernel(float t)
{
    volatile float t2=t*t;
    float h=fromBits(SIN_C[0]);
    for (int i=1;i<7;i++){volatile float m=t2*h;h=m+fromBits(SIN_C[i]);}
    volatile float r=t*h;
    return r;
}
/* 0x8c0eb864: returns remainder, *q = low word of trunc(|x|/y). Only the finite, y>0 path is reachable from sin/cos. */
static float reduce(float x,float y,int32_t *q)
{
    uint32_t sx=bits(x)&0x80000000u;
    float ax=fromBits(bits(x)&0x7fffffffu),ay=fromBits(bits(y)&0x7fffffffu);
    volatile float quo=ax/ay;
    uint32_t qb=bits(quo);
    float t=quo;
    if ((qb&0x7f800000u)<0x4b000000u) t=(float)ftrc(quo);
    float qf=t;   /* the original ORs in the quotient's sign bit, which is 0 for |x|/|y| */
    float qs=qf>2147483648.0f ? qf+(-4294967296.0f) : qf;
    *q=ftrc(qs);
    volatile float prod=qf*ay;
    volatile float rem=ax-prod;
    return fromBits(bits(rem)|sx);
}

static float core(float x,int isCos,int *err)
{
    int neg=0;
    uint32_t b=bits(x);
    *err=0;
    if (x!=x || (b&0x7fffffffu)==0x7f800000u) return fromBits(0x7f800001u);   /* 0x8c109b04 */
    if (b&0x80000000u){x=-x;neg=!isCos;}
    int32_t q;
    float r=reduce(x,PI4,&q);
    if (r>PI4) return isCos ? 1.0f : 0.0f;                                       /* 0x8c109b10 / 0x8c109b08 */
    int o=q&7;
    float t=r;
    if (o&1){volatile float s=r+(-PI4);t=s;}
    float v;
    if (!isCos) {
        switch (o) {
        case 0:case 7:v=sinKernel(t);break;
        case 1:case 2:v=cosKernel(t);break;
        case 3:case 4:v=-sinKernel(t);break;
        default:v=-cosKernel(t);break;
        }
        if (neg) v=-v;
    } else {
        switch (o) {
        case 0:case 7:v=cosKernel(t);break;
        case 1:case 2:v=-sinKernel(t);break;
        case 3:case 4:v=-cosKernel(t);break;
        default:v=sinKernel(t);break;
        }
    }
    return v;
}

static float wrap(float v,int *errno_)
{
    uint32_t b=bits(v);
    if ((b&0x7f800000u)==0x7f800000u) *errno_=(b&0x7fffffu)?0x44d:0x44c;
    return v;
}
float msrSinf(float x,int *err){int e;float v=core(x,0,&e);int w=0;v=wrap(v,&w);if(err)*err=w;return v;}
float msrCosf(float x,int *err){int e;float v=core(x,1,&e);int w=0;v=wrap(v,&w);if(err)*err=w;return v;}
