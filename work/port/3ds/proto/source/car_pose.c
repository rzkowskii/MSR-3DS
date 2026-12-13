#include "car_pose.h"
#include "asset_hash.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
/* Port of the pose part of the original car draw routine 0x8c0371c4 and of the matrix compose 0x8c097844.
 * Build with -ffp-contract=off. Every product goes through a volatile so the compiler cannot fuse it into the following add:
 * the oracle (and this port) model SH-4 FMAC as a rounded multiply followed by a rounded add. See qa/CARPOSE.md. */

static float constf(uint32_t bits){float v;memcpy(&v,&bits,4);return v;}
#define K_SPIN      constf(0x4622f8e0u)  /* literal 0x8c037318 / 0x8c037558 ...: rad -> 1/65536 turn (10430.219) */
#define K_BRAKE     constf(0x3d4ccccdu)  /* 0.05, literal 0x8c037308: car+0x210 threshold */
#define K_OUT_BRAKE constf(0x3c23d70au)  /* 0.01, literal 0x8c03730c: caliper outset while braking */
#define K_OUT_FREE  constf(0x3cf5c28fu)  /* 0.03, literal 0x8c037310: caliper outset otherwise */
#define K_TWO_PI    constf(0x40c90fdbu)  /* the oracle's FSCA model constant */
#define K_TURN      constf(0x47800000u)  /* 65536.0 */

static float fmul(float a,float b){volatile float p=a*b;return p;}
static float fadd(float a,float b){volatile float s=a+b;return s;}
static float fsub(float a,float b){volatile float s=a-b;return s;}
static float fdiv(float a,float b){volatile float q=a/b;return q;}
static float fneg(float a){uint32_t u;memcpy(&u,&a,4);u^=0x80000000u;memcpy(&a,&u,4);return a;}  /* FNEG flips the sign bit only */
static float rdf(const uint8_t *p,int off){float v;memcpy(&v,p+off,4);return v;}
static void put(uint8_t *car,int off,float v){memcpy(car+off,&v,4);}

/* FTRC in range (the only range a wheel angle reaches: |angle| < 205887 rad). Out of range the SH-4 saturates; NaN is taken as
 * 0x7fffffff here (the oracle's model differs for out of range values, see vehicle_wallprobe.c). */
static int32_t ftrc(float v)
{
    if (v!=v) return 0x7fffffff;
    if (v>=2147483648.0f) return 0x7fffffff;
    if (v<=-2147483648.0f) return (int32_t)0x80000000u;
    return (int32_t)v;
}
/* FSCA as modelled by the oracle: angle = (2pi * (x & 0xffff)) / 65536 in float, sin/cos in double rounded to float.
 * The real FSCA is an approximation with its own table; on hardware the last bits can differ. */
static void fsca(int32_t fpul,float *s,float *c)
{
    float angle=(float)(uint32_t)(fpul&0xffff);
    angle=fdiv(fmul(K_TWO_PI,angle),K_TURN);
    *s=(float)sin((double)angle);
    *c=(float)cos((double)angle);
}

/* 0x8c097844 = 0x8c097690(dst+48, parent, child+48) then 0x8c097728 for rows 0, 1, 2. */
void carPoseCompose(float dst[16],const float parent[16],const float child[16])
{
    const float *p=parent,*c=child;
    float t0=p[12],t1=p[13],t2=p[14];
    t0=fadd(fmul(c[12],p[0]),t0);t1=fadd(fmul(c[12],p[1]),t1);t2=fadd(fmul(c[12],p[2]),t2);
    t0=fadd(fmul(c[13],p[4]),t0);t1=fadd(fmul(c[13],p[5]),t1);t2=fadd(fmul(c[13],p[6]),t2);
    t0=fadd(fmul(c[14],p[8]),t0);t1=fadd(fmul(c[14],p[9]),t1);t2=fadd(fmul(c[14],p[10]),t2);
    dst[12]=t0;dst[13]=t1;dst[14]=t2;
    for (int r=0;r<3;r++) {
        const float *cr=c+4*r;float x,y,z;
        x=fmul(p[0],cr[0]);y=fmul(p[1],cr[0]);z=fmul(p[2],cr[0]);
        x=fadd(fmul(cr[1],p[4]),x);y=fadd(fmul(cr[1],p[5]),y);z=fadd(fmul(cr[1],p[6]),z);
        x=fadd(fmul(cr[2],p[8]),x);y=fadd(fmul(cr[2],p[9]),y);z=fadd(fmul(cr[2],p[10]),z);
        dst[4*r]=x;dst[4*r+1]=y;dst[4*r+2]=z;
    }
}

/* 0x8c03727a..0x8c037b40, one wheel (the original unrolls the loop; every copy does this). */
void carPoseWheelLocal(const uint8_t *car,int k,float spin[16],float steer[16])
{
    const uint8_t *w=car+CAR_POSE_WHEEL0+CAR_POSE_WHEEL_STRIDE*k;
    /* wheel 1 (front right) takes the steering angle of wheel 0 (0x8c0372c2: r6 - 108) */
    const uint8_t *sw=(k==1)?w-CAR_POSE_WHEEL_STRIDE:w;
    /* fcmp/gt: car+0x210 > 0.05 (NaN: false) */
    float out=(rdf(car,0x210)>K_BRAKE)?K_OUT_BRAKE:K_OUT_FREE;
    float ss,cs,st,ct;
    fsca(ftrc(fmul(rdf(w,0x20),K_SPIN)),&ss,&cs);
    fsca(ftrc(fmul(rdf(sw,0x1c),K_SPIN)),&st,&ct);
    float M[16];
    M[3]=0.0f;M[7]=0.0f;M[11]=0.0f;M[15]=1.0f;
    M[12]=(k&1)?rdf(car,0x3b8):fneg(rdf(car,0x3b8));
    M[14]=(k&2)?rdf(car,0x3c0):rdf(car,0x3bc);
    M[13]=rdf(w,0x08);
    M[0]=ct;M[1]=0.0f;M[2]=fneg(st);
    M[4]=fneg(fmul(ss,st));
    M[5]=cs;
    M[6]=fneg(fmul(ss,ct));
    M[8]=fmul(cs,st);
    M[9]=ss;
    M[10]=fmul(cs,ct);
    if (spin) memcpy(spin,M,sizeof M);
    M[0]=ct;M[1]=0.0f;M[2]=fneg(st);
    M[4]=0.0f;M[5]=1.0f;M[6]=0.0f;
    M[8]=st;M[9]=0.0f;M[10]=ct;
    float f9=fmul(M[0],out);
    if (k&1) {
        M[12]=fadd(M[12],f9);
        M[13]=fadd(fmul(out,M[1]),M[13]);
        M[14]=fadd(fmul(out,M[2]),M[14]);
    } else {
        M[12]=fsub(M[12],f9);
        M[13]=fsub(M[13],fmul(M[1],out));
        M[14]=fsub(M[14],fmul(M[2],out));
    }
    if (steer) memcpy(steer,M,sizeof M);
}

void carPoseWheelsLocal(const uint8_t *car,float spin[4][16],float steer[4][16])
{
    for (int k=0;k<4;k++) carPoseWheelLocal(car,k,spin?spin[k]:NULL,steer?steer[k]:NULL);
}

void carPoseBody(const uint8_t *car,float body[16])
{
    memcpy(body,car,16*sizeof(float));
    body[3]=0.0f;body[7]=0.0f;body[11]=0.0f;body[15]=1.0f;
}

/* 0x8c037262..0x8c037274: fldi0 to +0x0c/+0x1c/+0x2c, fldi1 to +0x3c */
void carPoseForceW(uint8_t *car)
{
    put(car,0x0c,0.0f);put(car,0x1c,0.0f);put(car,0x2c,0.0f);put(car,0x3c,1.0f);
}

void carPoseMeshMatrix(const float pose[16],const float o[3],float m[16])
{
    const float *R0=pose,*R1=pose+4,*R2=pose+8,*R3=pose+12;
    float ox=-o[0],oy=o[1],oz=-o[2];
    for (int i=0;i<3;i++) {
        m[i*4+3]=-R0[i];          /* column 0 */
        m[i*4+2]=R1[i];           /* column 1 */
        m[i*4+1]=-R2[i];          /* column 2 */
        m[i*4+0]=R3[i]-ox*R0[i]-oy*R1[i]-oz*R2[i]; /* column 3: translation */
    }
    m[15]=0.0f;m[14]=0.0f;m[13]=0.0f;m[12]=1.0f;
}

void carPoseBuild(const uint8_t *car,const CarPoseParts *parts,CarPose *out)
{
    float body[16],spin[4][16],steer[4][16];
    carPoseBody(car,body);
    carPoseWheelsLocal(car,spin,steer);
    float bodyOrigin[3]={0.0f,-parts->low,0.0f};
    carPoseMeshMatrix(body,bodyOrigin,out->body);
    for (int k=0;k<4;k++) {
        float *sw=out->spinWorld[k],*tw=out->steerWorld[k];
        sw[3]=sw[7]=sw[11]=0.0f;sw[15]=1.0f;tw[3]=tw[7]=tw[11]=0.0f;tw[15]=1.0f;
        carPoseCompose(sw,body,spin[k]);
        carPoseCompose(tw,body,steer[k]);
        carPoseMeshMatrix(sw,parts->wheelOrigin[k],out->wheel[k]);
    }
}

static bool readPoseLine(FILE *file,char *line,size_t capacity,uint32_t *hash)
{
    if (!fgets(line,capacity,file)) return false;
    if (hash) {
        if (!strchr(line,'\n')) return false;
        *hash=assetFnv32(*hash,line,strlen(line));
    }
    return true;
}

int carPosePartsLoadChecked(CarPoseParts *parts,const char *path,const uint32_t *expectedHash)
{
    static const char *names[4]={"WFL","WFR","WBL","WBR"};
    FILE *f=fopen(path,"rb");if (!f) return -1;
    CarPoseParts r;char line[256],name[16],extra;
    uint32_t hash=ASSET_FNV32_INIT;
    uint32_t *digest=expectedHash ? &hash : NULL;
    bool ok=readPoseLine(f,line,sizeof line,digest)&&!strcmp(line,"MSRCP1\n");
    ok=ok&&readPoseLine(f,line,sizeof line,digest)&&sscanf(line,"low %f %c",&r.low,&extra)==1&&isfinite(r.low)&&fabsf(r.low)<10;
    for (int k=0;ok&&k<4;k++) {
        float *o=r.wheelOrigin[k];
        ok=readPoseLine(f,line,sizeof line,digest)&&sscanf(line,"wheel %15s %f %f %f %c",name,&o[0],&o[1],&o[2],&extra)==4&&!strcmp(name,names[k])&&
           isfinite(o[0])&&isfinite(o[1])&&isfinite(o[2])&&fabsf(o[0])<10&&fabsf(o[1])<10&&fabsf(o[2])<10;
    }
    ok=ok&&!fgets(line,sizeof line,f)&&!ferror(f)&&(!expectedHash || hash==*expectedHash);
    if (fclose(f)!=0) ok=false;
    if (!ok) return -1;
    *parts=r;return 0;
}

int carPosePartsLoad(CarPoseParts *parts,const char *path)
{
    return carPosePartsLoadChecked(parts,path,NULL);
}
