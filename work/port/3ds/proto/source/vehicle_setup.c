#include "vehicle_setup.h"
#include <string.h>
/* Constants keep the original IEEE bit patterns (literal pools of 0x8c033a40). */
static float constf(uint32_t b){float f;memcpy(&f,&b,4);return f;}
#define K_WHEEL_DROP   constf(0xbe99999au)  /* 0x8c033c10, -0.3: added to the physics block suspension heights */
#define K_INERTIA_X    constf(0x3f571c72u)  /* 0x8c033d2c, 0.840278 -> +0x3ac */
#define K_INERTIA_Y    constf(0x3e31c71cu)  /* 0x8c033d30, 0.173611 -> +0x3b0 */
#define K_INERTIA_Z    constf(0x3e800000u)  /* 0x8c033d34, 0.25     -> +0x3b4 */
static float fadd(float a,float b){volatile float s=a+b;return s;}

static void put32(uint8_t *car,uint32_t off,uint32_t v){memcpy(car+off,&v,4);}
static void putf(uint8_t *car,uint32_t off,float v){memcpy(car+off,&v,4);}
static void put16(uint8_t *car,uint32_t off,uint16_t v){memcpy(car+off,&v,2);}
static uint32_t get32(const uint8_t *car,uint32_t off){uint32_t v;memcpy(&v,car+off,4);return v;}
static float bf(uint32_t bits){return constf(bits);}

#define WHEEL(k) (0x5cu+0x6cu*(uint32_t)(k))

/* 0x8c03b218: CAR definition -> record. r6 = autoFlag, r7 = driveWord. The AI test reads +0x418 written just before. */
static void setupFromDefinition(uint8_t *car,const VehicleCarParams *p,const VehicleSetupSlot *s)
{
    const uint32_t *d=p->def;
    put32(car,0x3dc,d[0x24/4]);                      /* Drive */
    put32(car,0x214,d[0x2c/4]);                      /* TopGear */
    put32(car,0x218,d[0x30/4]);                      /* ClutchSlip (shift length) */
    put32(car,0x21c,d[0x34/4]);                      /* PeakTorque * PerformanceScale */
    put32(car,0x220,d[0x38/4]);                      /* MaxRevs */
    put32(car,0x224,d[0x3c/4]);                      /* RedLine */
    put32(car,0x228,d[0x40/4]);                      /* DriveRatio */
    put32(car,0x2dc,d[0xac/4]);                      /* Turn */
    for(uint32_t k=0;k<8;k++)put32(car,0x22c+4*k,d[0x44/4+k]);    /* gear ratios, already multiplied by DriveRatio */
    for(uint32_t k=0;k<11;k++)put32(car,0x24c+4*k,d[0x64/4+k]);   /* torque curve */
    put32(car,0x278,d[0x90/4]);                      /* AirResistance (lands on the 12th curve word) */
    put32(car,0x27c,d[0x94/4]);                      /* HandbrakeMin */
    put32(car,0x280,d[0x98/4]);                      /* HandbrakeMax */
    put32(car,0x284,d[0x9c/4]);                      /* FrontBrake */
    put32(car,0x288,d[0xa0/4]);                      /* RearBrake */
    put32(car,0x28c,d[0xb0/4]);                      /* Weight */
    for(uint32_t k=0;k<13;k++)put32(car,0x298+4*k,d[0xc8/4+k]);   /* BrakeForceScale .. SpringRate */
    put32(car,0x2cc,d[0xb4/4]);                      /* SteerLimit */
    if(get32(car,0x418)==0)putf(car,0x2d0,bf(0x3f800000u));       /* AI: steering rate 1.0 */
    else put32(car,0x2d0,d[0xb8/4]);                 /* SteerRate */
    put32(car,0x2d4,(uint32_t)s->driveWord);
    put32(car,0x2d8,2);
    put32(car,0x2e0,(uint32_t)s->autoFlag);
    for(uint32_t k=0;k<4;k++){put32(car,0x2e4+4*k,0);put32(car,0x2f4+4*k,0);put32(car,WHEEL(k)+0x68,0);}
    put32(car,0x304,0);put32(car,0x308,0);put32(car,0x310,0);
    put32(car,0x314,0);put32(car,0x318,0);put32(car,0x31c,0);
}

static uint32_t bits(float f){uint32_t b;memcpy(&b,&f,4);return b;}
static float asfloat(uint32_t b){return constf(b);}

/* 0x8c033a40: body spec and physics block -> wheel records and the chassis offsets. Wheels 0 and 1 are the front pair, 2 and 3
 * the rear pair (this function treats them so; the labels of the physics ports agree). */
static void setupFromSpec(uint8_t *car,const VehicleCarParams *p,const VehicleSetupSlot *s)
{
    const uint32_t *b=p->block;
    put32(car,0x408,s->specRef);
    put32(car,0x3d8,0);
    for(uint32_t k=0;k<4;k++)put32(car,0x488+4*k,p->specHeader[k]);
    const uint32_t frontY=bits(p->wheelFront[1]),frontX=bits(p->wheelFront[0]);   /* spec +0x298, +0x294 */
    const uint32_t rearY=bits(p->wheelRear[1]),rearX=bits(p->wheelRear[0]);       /* spec +0x2a4, +0x2a0 */
    for(uint32_t k=0;k<2;k++){
        const uint32_t w=WHEEL(k);
        put32(car,w+0x54,frontY);put32(car,w+0x58,frontX);
        put32(car,w+0x00,b[0xa8/4]);put32(car,w+0x04,b[0xac/4]);
        put32(car,w+0x10,bits(fadd(asfloat(b[0xb0/4]),K_WHEEL_DROP)));
        put32(car,w+0x14,bits(fadd(asfloat(b[0xb4/4]),K_WHEEL_DROP)));
        put32(car,w+0x08,bits(fadd(asfloat(b[0xb4/4]),K_WHEEL_DROP)));
        put32(car,w+0x2c,b[0xb8/4]);put32(car,w+0x30,b[0xbc/4]);
    }
    for(uint32_t k=2;k<4;k++){
        const uint32_t w=WHEEL(k);
        put32(car,w+0x54,rearY);put32(car,w+0x58,rearX);
        put32(car,w+0x00,b[0xc0/4]);put32(car,w+0x04,b[0xc4/4]);
        put32(car,w+0x10,bits(fadd(asfloat(b[0xc8/4]),K_WHEEL_DROP)));
        put32(car,w+0x14,bits(fadd(asfloat(b[0xcc/4]),K_WHEEL_DROP)));
        put32(car,w+0x08,bits(fadd(asfloat(b[0xcc/4]),K_WHEEL_DROP)));
        put32(car,w+0x2c,b[0xd0/4]);put32(car,w+0x30,b[0xd4/4]);
    }
    for(uint32_t k=0;k<4;k++)put32(car,WHEEL(k)+0x60,0xffffffffu);
    put32(car,0x3b8,b[0x58/4]);put32(car,0x3bc,b[0x5c/4]);put32(car,0x3c0,b[0x60/4]);
    putf(car,0x3ac,K_INERTIA_X);putf(car,0x3b0,K_INERTIA_Y);putf(car,0x3b4,K_INERTIA_Z);
}

/* 0x8c03b198: definition grip -> wheel records (overwrites the block values of +0x2c / +0x30). */
static void setupWheelGrip(uint8_t *car,const VehicleCarParams *p)
{
    const uint32_t *d=p->def;
    for(uint32_t k=0;k<2;k++){put32(car,WHEEL(k)+0x2c,d[0xa4/4]);put32(car,WHEEL(k)+0x30,d[0xbc/4]);}
    for(uint32_t k=2;k<4;k++){put32(car,WHEEL(k)+0x2c,d[0xa8/4]);put32(car,WHEEL(k)+0x30,d[0xc0/4]);}
}

void vehicleSetupCar(uint8_t *car,const VehicleCarParams *p,const VehicleSetupSlot *s)
{
    if(s->mode!=1)memset(car,0,0x508);
    memset(car+0x214,0,0x10c);memset(car+0x5c,0,0x1b0);memset(car+0x320,0,20);
    put16(car,0x344,0);
    memset(car+0x348,0,0x18);               /* +0x348..+0x35f */
    memset(car+0x4fc,0,12);                 /* +0x4fc..+0x507 */
    memset(car+0x420,0,0x4c);               /* +0x420..+0x46b: the clear loop, +0x450..+0x45b and +0x458 stores */
    memset(car+0x3e0,0,0x14);               /* +0x3e0..+0x3f3 */
    put32(car,0x478,s->perCarRef);
    put32(car,0x41c,(uint32_t)s->defIndex);
    put32(car,0x418,(uint32_t)s->control);
    setupFromDefinition(car,p,s);
    setupFromSpec(car,p,s);
    setupWheelGrip(car,p);
    put32(car,0x480,0);
    put32(car,0x470,s->handleRef);
}

/* 0x8c03c048(car, 0x8c112200): the race init applies this fixed tuning table right after the spec setup (call at 0x8c03b6d4,
 * unconditional; the per-tick call at 0x8c03c214 is the gated one). Table words (MSR.BIN 0x8c112200, floats):
 * [0]=100 [1]=400 [2]=900 grip words, [3]=[4]=30 spring front/rear, [5]=[6]=70 damper front/rear, [7..9]=0.4 8.0 0.4 inertia,
 * [11]=[12]=0.05 and [13]=[14]=-0.55 wheel limits. Grip words (+0x2c/+0x30) are skipped: 0x8c03b198 overwrites them next.
 * The derived chassis call (0x8c0aa12a) sits between the spring and damper stores: the caller runs vehicleDeriveChassis. */
void vehicleSetupTuning(uint8_t *car)
{
    const float spring=bf(0x41f00000u),damper=bf(0x428c0000u);
    const float lim0=bf(0x3d4ccccdu),lim1=bf(0xbf0ccccdu);
    for(uint32_t k=0;k<4;k++){
        const uint32_t w=WHEEL(k);
        putf(car,w+0x00,spring);putf(car,w+0x04,damper);
        putf(car,w+0x10,lim0);putf(car,w+0x14,lim1);
    }
    putf(car,0x3ac,bf(0x3ecccccdu));putf(car,0x3b0,bf(0x41000000u));putf(car,0x3b4,bf(0x3ecccccdu));
}

void vehicleSetupNumber(uint8_t *car,int32_t listIndex,int32_t *nextHuman)
{
    put32(car,0x414,(uint32_t)listIndex);
    if(get32(car,0x418)==1){put32(car,0x410,(uint32_t)*nextHuman);(*nextHuman)++;}
    else put32(car,0x410,0xffffffffu);
}

int vehicleParamsLoad(VehicleCarParams *out,const uint8_t *bytes,uint32_t size)
{
    if(size!=VEHICLE_PARAMS_BYTES||memcmp(bytes,"MSRC",4)!=0)return -1;
    uint32_t version;memcpy(&version,bytes+4,4);
    if(version!=1)return -2;
    memcpy(out,bytes+8,sizeof(*out));
    return 0;
}
