#include "vehicle_groundfollow.h"
#include <math.h>
#include <string.h>
/* Constants are kept as the original IEEE bit patterns (literal pools and the table at 0x8c0f74xx). */
static float constf(uint32_t b){float f;memcpy(&f,&b,4);return f;}
#define K_GRAVITY      constf(0xc11cf5c3u)  /* literal at 0x8c0aa25c, -9.81 */
#define K_QUARTER      constf(0x3e800000u)  /* literal at 0x8c0aa270, 0.25 */
#define K_NOGROUND     constf(0xc60ca000u)  /* literal at 0x8c0aa394, -9000.0 */
#define K_PROBE_Y      constf(0x3e4ccccdu)  /* 0x8c0f7428, 0.2: wheel probe height in the car frame */
#define K_CLAMP        constf(0x41200000u)  /* 0x8c0f7430, 10.0 */
#define K_RIDE_REAR    constf(0x3e4ccccdu)  /* 0x8c0f7434 */
#define K_RIDE_FRONT   constf(0x3e4ccccdu)  /* 0x8c0f7438 */
#define K_DAMP_REAR    constf(0x40800000u)  /* 0x8c0f7440, 4.0 */
#define K_DAMP_FRONT   constf(0x3f800000u)  /* 0x8c0f7444, 1.0 */
#define K_DITHER       constf(0x3ba3d70au)  /* 0x8c0f7468, 0.005 */
#define K_MIN_UP       constf(0x3f000000u)  /* literal at 0x8c0aa8c8, 0.5 */
#define K_THOUSAND     constf(0x447a0000u)  /* literal at 0x8c0aa258, 1000.0 */
#define K_HALF         constf(0x3f000000u)  /* literal at 0x8c0aa264, 0.5 */
#define K_TERRAIN_NONE constf(0xc61c4000u)  /* literal at 0x8c099cf8, -10000.0 */
#define K_RATE         constf(0x3f800000u)  /* 0x8c0f1dd8, 1.0 (pedal B slew rate per tick) */

/* Every product goes through a volatile so a compiler may not fuse it into the following add (SH-4 FMAC is modelled as
 * a rounded multiply followed by a rounded add, like the oracle). */
static float fmul(float a,float b){volatile float p=a*b;return p;}
static float fadd(float a,float b){volatile float s=a+b;return s;}
static float fsub(float a,float b){volatile float s=a-b;return s;}
static float fdiv(float a,float b){volatile float q=a/b;return q;}
/* FTRC: truncate towards zero, saturating like the SH-4. NaN follows the SH-4 invalid result (0x7fffffff). */
static int32_t ftrc(float v)
{
    if (v!=v) return 0x7fffffff;
    if (v>=2147483648.0f) return 0x7fffffff;
    if (v<=-2147483648.0f) return (int32_t)0x80000000u;
    return (int32_t)v;
}
/* FIPR with the fourth lane zero on both sides: products rounded, summed lane 0..3 starting from 0 (the oracle's exact IEEE FIPR). */
static float dot3(const float a[3],const float b[3])
{
    volatile float p0=a[0]*b[0],p1=a[1]*b[1],p2=a[2]*b[2],p3=0.0f*0.0f;
    float sum=0.0f;sum=sum+p0;sum=sum+p1;sum=sum+p2;sum=sum+p3;
    return sum;
}
/* 0x8c02bfcc */
static float length3(const float v[3]){return sqrtf(dot3(v,v));}
/* 0x8c02bfdc: out = in * (1/sqrt(|in|^2)); out may alias in. Written z, y, x like the original. */
static void normalise3(float out[3],const float in[3])
{
    float s=sqrtf(dot3(in,in));
    float inv=1.0f/s;
    float z=fmul(in[2],inv),y=fmul(in[1],inv),x=fmul(in[0],inv);
    out[2]=z;out[1]=y;out[0]=x;
}
/* 0x8c09755a: out = a x b, components (a1*b2-a2*b1, a2*b0-a0*b2, a0*b1-a1*b0), each product rounded. out must not alias a or b. */
static void cross3(float out[3],const float a[3],const float b[3])
{
    out[0]=fsub(fmul(a[1],b[2]),fmul(a[2],b[1]));
    out[1]=fsub(fmul(a[2],b[0]),fmul(a[0],b[2]));
    out[2]=fsub(fmul(a[0],b[1]),fmul(a[1],b[0]));
}
/* 0x8c0975b2: out = a - (a.b)*b with the dot recomputed per component after the in-place update. */
static void reject3(float out[3],const float a[3],const float b[3])
{
    for (int i=0;i<3;i++){float d=dot3(a,b);out[i]=fsub(a[i],fmul(b[i],d));}
}

/* ---- track blob access (little endian host) ---- */
static float rdf(const uint8_t *p){float v;memcpy(&v,p,4);return v;}
static int32_t rdi(const uint8_t *p){int32_t v;memcpy(&v,p,4);return v;}
static uint16_t rdu16(const uint8_t *p){uint16_t v;memcpy(&v,p,2);return v;}

/* 0x8c099c2c */
float vehicleTerrainLookup(const uint8_t *track,int32_t disabled,const float pos[3],float normalOut[3],int32_t *surfaceOut)
{
    *surfaceOut=-1;
    if (track==NULL||disabled!=0){normalOut[0]=0.0f;normalOut[1]=1.0f;normalOut[2]=0.0f;return 0.0f;}
    float height=K_TERRAIN_NONE;
    float px=fsub(pos[0],rdf(track+12));
    float pz=fsub(pos[2],rdf(track+16));
    float inv=rdf(track+24);
    int32_t ix=ftrc(fmul(px,inv)),iz=ftrc(fmul(pz,inv));
    /* 16x16 table of byte offsets at +0x1c, row = iz&15 (64 bytes), column = ix&15 */
    int32_t bucket=rdi(track+28+(((uint32_t)iz&15u)<<6)+(((uint32_t)ix&15u)<<2));
    if (bucket==0) return height;
    uint32_t key=((uint32_t)iz<<16)|(uint32_t)ix;
    const uint8_t *node=track+bucket;
    for (;;) {                                  /* chain of nodes: +0 next offset (relative to the node, 0 ends), +4 key */
        if ((uint32_t)rdi(node+4)==key) break;
        int32_t next=rdi(node);
        if (next==0) return height;
        node+=next;
    }
    int32_t count=rdi(node+8);
    const uint8_t *tri=node+24;                 /* 8 byte triangles: three u16 vertex indices (bit 15 ignored), u16 surface id */
    const uint8_t *vtx=track+0x41c;
    for (int32_t k=0;k<count;k++,tri+=8) {
        const uint8_t *va=vtx+12*(uint32_t)(rdu16(tri)&0x7fffu);
        const uint8_t *vb=vtx+12*(uint32_t)(rdu16(tri+2)&0x7fffu);
        const uint8_t *vc=vtx+12*(uint32_t)(rdu16(tri+4)&0x7fffu);
        float ax=rdf(va),ay=rdf(va+4),az=rdf(va+8);
        float bx=rdf(vb),by=rdf(vb+4),bz=rdf(vb+8);
        float cx=rdf(vc),cy=rdf(vc+4),cz=rdf(vc+8);
        if (az>pz) continue;                    /* vertices are stored with z ascending: a.z <= pz <= c.z */
        if (pz>cz) continue;
        float lo=ax,mid=bx,hi=cx,t;
        if (lo>mid){t=lo;lo=mid;mid=t;}
        if (mid>hi){t=mid;mid=hi;hi=t;}
        if (lo>mid) lo=mid;
        if (lo>px) continue;                    /* x range of the three vertices */
        if (px>hi) continue;
        float e1=fsub(fmul(fsub(ax,px),fsub(bz,az)),fmul(fsub(az,pz),fsub(bx,ax)));
        float e2=fsub(fmul(fsub(bx,px),fsub(cz,bz)),fmul(fsub(bz,pz),fsub(cx,bx)));
        float e3=fsub(fmul(fsub(cx,px),fsub(az,cz)),fmul(fsub(cz,pz),fsub(ax,cx)));
        if (e1>0.0f||e2>0.0f||e3>0.0f) {        /* inside when the three edge functions do not disagree in sign */
            if (0.0f>e1||0.0f>e2||0.0f>e3) continue;
        }
        float ux=fsub(bx,ax),uy=fsub(by,ay),uz=fsub(bz,az);
        float vx=fsub(cx,ax),vy=fsub(cy,ay),vz=fsub(cz,az);
        float n[3];
        n[0]=fsub(fmul(uy,vz),fmul(uz,vy));
        n[1]=fsub(fmul(uz,vx),fmul(ux,vz));
        n[2]=fsub(fmul(ux,vy),fmul(uy,vx));
        float q=fmul(n[2],fsub(pz,az));
        q=fadd(q,fmul(fsub(px,ax),n[0]));
        q=fdiv(q,n[1]);
        float hy=fsub(ay,q);
        float inv_len=fdiv(1.0f,length3(n));
        if (0.0f>n[1]) inv_len=-inv_len;
        height=hy;
        normalOut[0]=fmul(n[0],inv_len);normalOut[1]=fmul(n[1],inv_len);normalOut[2]=fmul(n[2],inv_len);
        *surfaceOut=(int32_t)rdu16(tri+6);
    }
    return height;
}
float vehicleTerrainFromTrack(void *ctx,const float pos[3],float normalOut[3],int32_t *surfaceOut)
{
    const VehicleTrackRef *ref=(const VehicleTrackRef *)ctx;
    return vehicleTerrainLookup(ref->track,ref->disabled,pos,normalOut,surfaceOut);
}

/* 0x8c0aa1ae */
void vehicleGroundFollow(VehicleGroundCar *car,float step,VehicleTerrainFn terrain,void *ctx)
{
    float *m=car->matrix;
    float w[4][3]={{0}};
    float acc=0.0f;                             /* fr14: summed vertical correction */
    for (int i=0;i<4;i++) {
        float off[3];
        off[0]=(i&1)?car->halfTrack:-car->halfTrack;
        off[1]=K_PROBE_Y;
        off[2]=(i&2)?car->rearZ:car->frontZ;
        float *p=w[i];
        for (int c=0;c<3;c++) {                 /* 0x8c097690: position + off0*row0 + off1*row1 + off2*row2 */
            float v=m[12+c];
            v=fadd(v,fmul(off[0],m[c]));
            v=fadd(v,fmul(off[1],m[4+c]));
            v=fadd(v,fmul(off[2],m[8+c]));
            p[c]=v;
        }
        float nrm[3];int32_t surf;
        float h=terrain(ctx,p,nrm,&surf);       /* normal and surface id are not used */
        float x=p[0],z=p[2];
        int32_t ix=ftrc(x),iz=ftrc(z);
        float ground=fadd(h,car->wheel[i].radiusOffset);
        float sum=fsub(x,(float)ix);sum=fadd(sum,z);sum=fsub(sum,(float)iz);
        ground=fsub(ground,fmul(sum,K_DITHER));
        float d;                                /* penetration: terrain above the wheel */
        if (K_NOGROUND>ground) {d=0.0f;ground=p[1];}
        else d=fsub(ground,p[1]);
        float ride=(i&2)?K_RIDE_REAR:K_RIDE_FRONT;
        float damp=(i&2)?K_DAMP_REAR:K_DAMP_FRONT;
        if (d>0.0f) {acc=fadd(acc,fmul(K_QUARTER,d));p[1]=ground;}
        float y=p[1];
        if (y>fadd(ground,ride)) {
            float limit=fadd(K_CLAMP,ground);
            if (y>limit) p[1]=limit;
            else {                              /* spring: pulls the wheel down towards ground + ride */
                float t=fsub(y,ground);
                float g=fdiv(K_GRAVITY,fmul(step,step));
                t=fsub(t,ride);t=fmul(t,g);t=fmul(t,damp);
                float neg=-t;
                acc=fsub(acc,neg);
                p[1]=fsub(p[1],neg);
                car->velocity[1]=fsub(car->velocity[1],neg);
            }
        }
    }
    m[13]=fadd(m[13],acc);
    float right[3],fwd[3],up[3];                /* sp+48 (C), sp+36 (B), sp+24 (A) in the original */
    for (int c=0;c<3;c++) {
        right[c]=fsub(fsub(fadd(w[1][c],w[3][c]),w[0][c]),w[2][c]);
        fwd[c]=fsub(fsub(fadd(w[3][c],w[2][c]),w[1][c]),w[0][c]);
    }
    cross3(up,fwd,right);
    if (K_MIN_UP>up[1]) up[1]=K_MIN_UP;
    normalise3(up,up);
    reject3(fwd,fwd,up);
    normalise3(m+8,fwd);
    m[4]=up[0];m[5]=up[1];m[6]=up[2];
    cross3(m,m+4,m+8);
    car->angular[0]=dot3(m+8,car->axisForward);
    car->angular[2]=dot3(m+4,car->axisUp);
}

/* 0x8c0aa12a */
void vehicleDeriveChassis(VehicleGroundCar *car,float step)
{
    float rear=car->rearZ,front=car->frontZ;
    float a=car->chassisScale,m=car->chassisMass;
    float k=fdiv(m,K_THOUSAND);
    float negFront=-front;
    float f4=fmul(fmul(car->wheel[0].spring,a),k);
    float f5=fmul(fmul(car->wheel[2].spring,a),k);
    float dt2=fmul(step,step);
    float f10=fmul(f4,f5);
    float gd=fdiv(K_GRAVITY,dt2);
    float num=fmul(fmul(m,gd),K_HALF);
    float t=fdiv(fmul(f10,negFront),fmul(f4,rear));
    t=fadd(t,f5);
    float f10r=fmul(f10,rear);
    float f5n=fmul(f5,negFront);
    car->derived3c4=fdiv(num,t);
    float u=fdiv(f10r,f5n);
    u=fadd(u,f4);
    float gd2=fdiv(K_GRAVITY,fmul(step,step));
    float v=fmul(m,gd2);
    v=fmul(v,K_HALF);
    car->derived3c8=fdiv(v,u);
}

/* 0x8c03c14e */
void vehiclePhysicsEntry(VehicleGroundCar *car,int32_t debugFlag,const void *debugTable,const VehiclePhysicsHooks *hooks,void *ctx)
{
    float prev[16];
    car->flags46c&=0xfffffffeu;
    car->flags40c=0;
    if (car->button32f!=0) car->flags40c|=8u;
    float b=car->pedalB;
    if (b==0.0f) car->smoothedPedalB=0.0f;
    else if (b>car->smoothedPedalB) {            /* rising: S = S + rate*B, then at most B */
        float s=car->smoothedPedalB;
        s=fadd(s,fmul(K_RATE,car->pedalB));
        car->smoothedPedalB=s;
        if (car->smoothedPedalB>car->pedalB) car->smoothedPedalB=car->pedalB;
    } else if (car->smoothedPedalB>car->pedalB) { /* falling: S = S - B*rate, then at least B */
        float s=fsub(car->smoothedPedalB,fmul(car->pedalB,K_RATE));
        car->smoothedPedalB=s;
        if (car->pedalB>car->smoothedPedalB) car->smoothedPedalB=car->pedalB;
    }
    if (debugFlag!=0 && hooks && hooks->debugFill) hooks->debugFill(car,debugTable,ctx);
    memcpy(prev,car,sizeof prev);
    if (hooks && hooks->mainStep) hooks->mainStep(car,ctx);
    if (hooks && hooks->wallStep) hooks->wallStep(car,car,prev,ctx);
}
