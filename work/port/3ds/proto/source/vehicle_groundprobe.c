#include "vehicle_groundprobe.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
/* Constants are kept as the original IEEE bit patterns. */
static float constf(uint32_t b){float f;memcpy(&f,&b,4);return f;}
#define K_NOHIT constf(0xc61c4000u)   /* literal at 0x8c09a3b4, -10000.0 */
#define K_255   constf(0x437f0000u)   /* literal at 0x8c09a3b8, 255.0 */

/* Every product goes through a volatile so a compiler may not fuse it into the following add (an SH-4 FMAC is a rounded product then a
 * rounded add in the oracle). */
static float fmul(float a,float b){volatile float p=a*b;return p;}
static float fadd(float a,float b){volatile float s=a+b;return s;}
static float fsub(float a,float b){volatile float s=a-b;return s;}
static float fdiv(float a,float b){volatile float q=a/b;return q;}
/* FTRC: truncate towards zero, saturating like the SH-4; NaN gives 0 (the oracle; the SH-4 manual may differ). */
static int32_t ftrc(float v)
{
    if (v!=v) return 0;                 /* NaN: the oracle (Java cast semantics) gives 0, see the header */
    if (v>=2147483648.0f) return 0x7fffffff;
    if (v<=-2147483648.0f) return (int32_t)0x80000000u;
    return (int32_t)v;
}
/* 0x8c02bfcc: sqrt(FIPR(v,v)) with the fourth lane zero (exact IEEE products summed lane 0..3 from 0). */
static float length3(const float v[3])
{
    volatile float p0=v[0]*v[0],p1=v[1]*v[1],p2=v[2]*v[2],p3=0.0f*0.0f;
    float sum=0.0f;sum=sum+p0;sum=sum+p1;sum=sum+p2;sum=sum+p3;
    return sqrtf(sum);
}
static float rdf(const uint8_t *p){float v;memcpy(&v,p,4);return v;}
static int32_t rdi(const uint8_t *p){int32_t v;memcpy(&v,p,4);return v;}
static uint16_t rdu16(const uint8_t *p){uint16_t v;memcpy(&v,p,2);return v;}

typedef struct { float height; float normal[3]; int32_t U,V; } TriHit;

/* Both lookups accept the same triangles. 0x8c099c2c evaluates the chassis
 * height as a plane, while 0x8c09a2c4 uses barycentric weights for the wheel. */
static int triangleHit(float px,float pz,const float A[3],const float B[3],const float Cv[3],bool chassis,TriHit *o)
{
    float ax=A[0],ay=A[1],az=A[2],bx=B[0],by=B[1],bz=B[2],cx=Cv[0],cy=Cv[1],cz=Cv[2],t;
    if (az>pz) return 0;                    /* vertices are stored with z ascending: a.z <= pz <= c.z */
    if (pz>cz) return 0;
    float lo=ax,mid=bx,hi=cx;
    if (lo>mid){t=lo;lo=mid;mid=t;}
    if (mid>hi){t=mid;mid=hi;hi=t;}
    if (lo>mid) lo=mid;
    if (lo>px) return 0;                    /* x range of the three vertices */
    if (px>hi) return 0;
    float e1=fsub(fmul(fsub(ax,px),fsub(bz,az)),fmul(fsub(az,pz),fsub(bx,ax)));
    float e2=fsub(fmul(fsub(bx,px),fsub(cz,bz)),fmul(fsub(bz,pz),fsub(cx,bx)));
    float e3=fsub(fmul(fsub(cx,px),fsub(az,cz)),fmul(fsub(cz,pz),fsub(ax,cx)));
    if (e1>0.0f||e2>0.0f||e3>0.0f) {        /* inside when the three edge functions do not disagree in sign */
        if (0.0f>e1||0.0f>e2||0.0f>e3) return 0;
    }
    float px_ax=fsub(px,ax),pz_az=fsub(pz,az);
    float bx_ax=fsub(bx,ax),bz_az=fsub(bz,az),cx_ax=fsub(cx,ax),cz_az=fsub(cz,az);
    float by_ay=fsub(by,ay),cy_ay=fsub(cy,ay);
    float p0=fmul(bx_ax,cz_az),p1=fmul(bz_az,cx_ax);
    float n[3];
    n[0]=fsub(fmul(by_ay,cz_az),fmul(bz_az,cy_ay));
    n[2]=fsub(fmul(bx_ax,cy_ay),fmul(by_ay,cx_ax));
    n[1]=fsub(p1,p0);
    if (chassis) {
        float q=fmul(n[2],pz_az);
        q=fadd(q,fmul(px_ax,n[0]));
        o->height=fsub(ay,fdiv(q,n[1]));
    } else {
        float s=fsub(fmul(cz_az,px_ax),fmul(cx_ax,pz_az));
        float D=fsub(p0,p1);
        float u=fdiv(s,D),v;
        if (cz_az==0.0f){
            v=fdiv(fsub(px_ax,fmul(bx_ax,u)),cx_ax);
        } else {
            v=fdiv(fsub(pz_az,fmul(bz_az,u)),cz_az);
        }
        float h=ay;
        h=fadd(h,fmul(by_ay,u));
        h=fadd(h,fmul(cy_ay,v));
        o->height=h;
        o->U=ftrc(fmul(u,K_255));
        o->V=ftrc(fmul(v,K_255));
    }
    float inv_len=fdiv(1.0f,length3(n));
    if (0.0f>n[1]) inv_len=-inv_len;
    o->normal[0]=fmul(n[0],inv_len);o->normal[1]=fmul(n[1],inv_len);o->normal[2]=fmul(n[2],inv_len);
    return 1;
}

/* One colour channel: c0 + ((c1-c0)*U >> 8) + ((c2-c0)*V >> 8), 32 bit wrapping multiplies, negative results clamped to 0. */
static int32_t sar8(int32_t x){return x>>8;}
static int32_t channel(int c0,int c1,int c2,int32_t U,int32_t V)
{
    int32_t d1=(int32_t)((uint32_t)(c1-c0)*(uint32_t)U);
    int32_t d2=(int32_t)((uint32_t)(c2-c0)*(uint32_t)V);
    int32_t r=(int32_t)((uint32_t)c0+(uint32_t)sar8(d1)+(uint32_t)sar8(d2));
    if (r<0) r=0;
    return r;
}
static uint32_t colourWord(const uint8_t *c0,const uint8_t *c1,const uint8_t *c2,int32_t U,int32_t V)
{
    int32_t ch2=channel(c0[2],c1[2],c2[2],U,V);
    int32_t ch1=channel(c0[1],c1[1],c2[1],U,V);
    int32_t ch0=channel(c0[0],c1[0],c2[0],U,V);
    return ((uint32_t)ch2<<16)|((uint32_t)ch1<<8)|(uint32_t)ch0;
}
static uint16_t vertexMask(uint16_t i0,uint16_t i1,uint16_t i2)
{
    return (uint16_t)(((i0>>15)&1u)|(((i1>>15)&1u)<<1)|(((i2>>15)&1u)<<2));
}

/* 0x8c09a2c4 */
float vehicleGroundProbe(const uint8_t *track,int32_t disabled,const float pos[3],float normalOut[3],uint32_t *rgbOut,int32_t *flagsOut,uint16_t *maskOut)
{
    *flagsOut=-1;
    if (track==NULL||disabled!=0){normalOut[0]=0.0f;normalOut[1]=1.0f;normalOut[2]=0.0f;return 0.0f;}
    float height=K_NOHIT;
    float px=fsub(pos[0],rdf(track+12));
    float pz=fsub(pos[2],rdf(track+16));
    float inv=rdf(track+24);
    int32_t ix=ftrc(fmul(px,inv)),iz=ftrc(fmul(pz,inv));
    int32_t bucket=rdi(track+28+(((uint32_t)iz&15u)<<6)+(((uint32_t)ix&15u)<<2));
    if (bucket==0) return height;
    uint32_t key=((uint32_t)iz<<16)|(uint32_t)ix;
    const uint8_t *node=track+bucket;
    for (;;) {                                  /* chain: +0 next offset (relative to the node, 0 ends), +4 key */
        if ((uint32_t)rdi(node+4)==key) break;
        int32_t next=rdi(node);
        if (next==0) return height;
        node+=next;
    }
    int32_t count=rdi(node+8);
    const uint8_t *tri=node+24;                 /* 8 byte triangles: three u16 vertex indices (bit 15 = vertex flag), u16 surface id */
    const uint8_t *vtx=track+0x41c;
    int32_t nverts=rdi(track+4);
    const uint8_t *col=vtx+12*(int64_t)nverts;
    for (int32_t k=0;k<count;k++,tri+=8) {
        uint16_t i0=rdu16(tri),i1=rdu16(tri+2),i2=rdu16(tri+4);
        uint32_t m0=i0&0x7fffu,m1=i1&0x7fffu,m2=i2&0x7fffu;
        const uint8_t *va=vtx+12*(size_t)m0,*vb=vtx+12*(size_t)m1,*vc=vtx+12*(size_t)m2;
        float A[3]={rdf(va),rdf(va+4),rdf(va+8)},B[3]={rdf(vb),rdf(vb+4),rdf(vb+8)},Cv[3]={rdf(vc),rdf(vc+4),rdf(vc+8)};
        TriHit hit;
        if (!triangleHit(px,pz,A,B,Cv,false,&hit)) continue;
        *maskOut=vertexMask(i0,i1,i2);
        *rgbOut=colourWord(col+4*(size_t)m0,col+4*(size_t)m1,col+4*(size_t)m2,hit.U,hit.V);
        height=hit.height;
        normalOut[0]=hit.normal[0];normalOut[1]=hit.normal[1];normalOut[2]=hit.normal[2];
        *flagsOut=(int32_t)rdu16(tri+6);
        /*LAST_WINS*/
    }
    return height;
}

static void fillSample(VehicleGroundSample *out,float h,const float n[3],uint32_t rgb,int32_t flags,uint16_t mask,int hitOrNoTrack)
{
    out->height=h;out->flags=flags;
    if (hitOrNoTrack==2){out->normal[0]=n[0];out->normal[1]=n[1];out->normal[2]=n[2];out->rgb=rgb;out->surf=mask;}
    else {out->normal[0]=0.0f;out->normal[1]=1.0f;out->normal[2]=0.0f;out->rgb=0;out->surf=0xffffu;}
}
void vehicleGroundProbeSample(const uint8_t *track,int32_t disabled,const float pos[3],VehicleGroundSample *out)
{
    float n[3]={0.0f,1.0f,0.0f};uint32_t rgb=0;int32_t flags=-1;uint16_t mask=0xffffu;
    float h=vehicleGroundProbe(track,disabled,pos,n,&rgb,&flags,&mask);
    fillSample(out,h,n,rgb,flags,mask,flags>=0?2:0);   /* a hit stores the u16 surface id (>= 0), even when degenerate geometry makes the height NaN */
}

/* ---------------------------------------------------------------- 3DS collision grid converter */
int vehicleGroundGridInit(VehicleGroundGrid *g,const CollisionGrid *grid,uint32_t rgb)
{
    memset(g,0,sizeof *g);
    if (!grid||!grid->cells||!grid->vertices||grid->cellCount==0||!(grid->cellSize>0.0f)) return 1;
    int32_t minX=grid->cells[0].x,maxX=minX,minZ=grid->cells[0].z,maxZ=minZ;
    for (uint32_t i=1;i<grid->cellCount;i++) {
        int32_t x=grid->cells[i].x,z=grid->cells[i].z;
        if (x<minX) minX=x;
        if (x>maxX) maxX=x;
        if (z<minZ) minZ=z;
        if (z>maxZ) maxZ=z;
    }
    int64_t w=(int64_t)maxX-minX+1,h=(int64_t)maxZ-minZ+1;
    if (w*h>(1<<22)) return 2;
    uint32_t *table=calloc((size_t)(w*h),sizeof *table);
    if (!table) return 3;
    for (uint32_t i=0;i<grid->cellCount;i++) {
        size_t slot=(size_t)((int64_t)(grid->cells[i].z-minZ)*w+(grid->cells[i].x-minX));
        if (!table[slot]) table[slot]=i+1;
    }
    g->grid=grid;g->originX=grid->originX;g->originZ=grid->originZ;g->invCell=1.0f/grid->cellSize;
    g->minCx=minX;g->minCz=minZ;g->width=(int32_t)w;g->height=(int32_t)h;g->table=table;g->rgb=rgb&0x00ffffffu;
    return 0;
}
void vehicleGroundGridFree(VehicleGroundGrid *g){free(g->table);free(g->colours);memset(g,0,sizeof *g);}

/* Orders three vertices by ascending z (stable), carrying the raw index words. */
static void sortByZ(const float *v[3],uint16_t raw[3])
{
    /*GRID_SORT*/
    for (int i=1;i<3;i++)
        for (int j=i;j>0&&v[j-1][2]>v[j][2];j--) {
            const float *tv=v[j];v[j]=v[j-1];v[j-1]=tv;
            uint16_t tr=raw[j];raw[j]=raw[j-1];raw[j-1]=tr;
        }
}

static float probeGrid(const VehicleGroundGrid *g,const float pos[3],bool chassis,float normalOut[3],
                       uint32_t *rgbOut,int32_t *flagsOut,uint16_t *maskOut)
{
    *flagsOut=-1;
    if (g==NULL||g->table==NULL){normalOut[0]=0.0f;normalOut[1]=1.0f;normalOut[2]=0.0f;return 0.0f;}
    float height=K_NOHIT;
    float px=fsub(pos[0],g->originX);
    float pz=fsub(pos[2],g->originZ);
    int32_t ix=ftrc(fmul(px,g->invCell)),iz=ftrc(fmul(pz,g->invCell));
    int64_t cx=(int64_t)ix-g->minCx,cz=(int64_t)iz-g->minCz;
    if (cx<0||cz<0||cx>=g->width||cz>=g->height) return height;
    uint32_t ci=g->table[(int64_t)(iz-g->minCz)*g->width+(ix-g->minCx)];
    if (ci==0) return height;
    const CollisionCell *cell=&g->grid->cells[ci-1];
    for (uint32_t k=0;k<cell->count;k++) {
        const CollisionTriangle *tr=&cell->triangles[k];
        uint16_t raw[3]={tr->index[0],tr->index[1],tr->index[2]};
        if ((raw[0]&0x7fffu)>=g->grid->vertexCount||(raw[1]&0x7fffu)>=g->grid->vertexCount||(raw[2]&0x7fffu)>=g->grid->vertexCount) continue;
        const CollisionVertex *c0=&g->grid->vertices[raw[0]&0x7fffu],*c1=&g->grid->vertices[raw[1]&0x7fffu],*c2=&g->grid->vertices[raw[2]&0x7fffu];
        /* Exact pre-reject: triangleHit returns 0 when sorted a.z > pz, pz > c.z, min x > px or px > max x. Its a.z/c.z and lo/hi are
         * always one of the three input values, so "all three above" (or below) implies its test; a NaN makes every comparison
         * false and leaves the triangle to triangleHit, as before. Skipped triangles had no side effect. */
        if ((c0->z>pz&&c1->z>pz&&c2->z>pz)||(pz>c0->z&&pz>c1->z&&pz>c2->z)||
            (c0->x>px&&c1->x>px&&c2->x>px)||(px>c0->x&&px>c1->x&&px>c2->x)) continue;
        const float *v[3];
        float vv[3][3];
        for (int i=0;i<3;i++){const CollisionVertex *cv=&g->grid->vertices[raw[i]&0x7fffu];vv[i][0]=cv->x;vv[i][1]=cv->y;vv[i][2]=cv->z;v[i]=vv[i];}
        sortByZ(v,raw);
        TriHit hit;
        if (!triangleHit(px,pz,v[0],v[1],v[2],chassis,&hit)) continue;
        if (!chassis) {
            *maskOut=vertexMask(raw[0],raw[1],raw[2]);
            const uint8_t *col=g->colours;   /* vehicleGroundGridLoadColours checked every index of the grid */
            *rgbOut=col ? colourWord(col+4*(size_t)(raw[0]&0x7fffu),col+4*(size_t)(raw[1]&0x7fffu),col+4*(size_t)(raw[2]&0x7fffu),hit.U,hit.V)
                        : g->rgb;
        }
        height=hit.height;
        normalOut[0]=hit.normal[0];normalOut[1]=hit.normal[1];normalOut[2]=hit.normal[2];
        *flagsOut=(int32_t)tr->flags;
    }
    return height;
}

float vehicleGroundGridProbe(const VehicleGroundGrid *g,const float pos[3],float normalOut[3],uint32_t *rgbOut,int32_t *flagsOut,uint16_t *maskOut)
{
    return probeGrid(g,pos,false,normalOut,rgbOut,flagsOut,maskOut);
}

float vehicleGroundGridTerrain(const VehicleGroundGrid *g,const float pos[3],float normalOut[3],int32_t *surfaceOut)
{
    return probeGrid(g,pos,true,normalOut,NULL,surfaceOut,NULL);
}

void vehicleGroundGridSample(const VehicleGroundGrid *g,const float pos[3],VehicleGroundSample *out)
{
    float n[3]={0.0f,1.0f,0.0f};uint32_t rgb=0;int32_t flags=-1;uint16_t mask=0xffffu;
    float h=vehicleGroundGridProbe(g,pos,n,&rgb,&flags,&mask);
    fillSample(out,h,n,rgb,flags,mask,flags>=0?2:0);
}

void vehicleGroundCarColour(const VehicleGroundGrid *g,uint8_t *car)
{
    if (!g||!g->table) return;
    float m[16],halfTrack,front,rear;
    memcpy(m,car,sizeof m);memcpy(&halfTrack,car+0x3b8,4);memcpy(&front,car+0x3bc,4);memcpy(&rear,car+0x3c0,4);
    uint8_t slot[4][4];
    for (int k=0;k<4;k++) {
        float local[3]={(k&1)?halfTrack:-halfTrack,0.0f,(k&2)?rear:front};
        float pos[3],n[3];
        /* 0x8c097690: position row, then one FMAC per basis row */
        for (int i=0;i<3;i++) pos[i]=fadd(fadd(fadd(m[12+i],fmul(local[0],m[i])),fmul(local[1],m[4+i])),fmul(local[2],m[8+i]));
        uint32_t rgb;int32_t flags;uint16_t mask=0xffffu;
        memcpy(&rgb,car+0x3d0,4);
        (void)vehicleGroundGridProbe(g,pos,n,&rgb,&flags,&mask);
        memcpy(slot[k],&rgb,4);
    }
    uint8_t out[4];
    for (int i=0;i<3;i++) out[i]=(uint8_t)(((unsigned)slot[0][i]+slot[1][i]+slot[2][i]+slot[3][i])>>2);
    out[3]=0xff;
    memcpy(car+0x3d0,out,4);
}

uint32_t vehicleGroundCarFace(const VehicleGroundGrid *g,const uint8_t *car)
{
    uint32_t word;memcpy(&word,car+0x3d0,4);
    return g&&g->colours&&(word>>24) ? word : 0xffffffffu;
}

bool vehicleGroundStartHeight(const CollisionGrid *grid,float x,float z,float *height)
{
    VehicleGroundGrid ground;
    if (vehicleGroundGridInit(&ground,grid,0)) return false;
    const float position[3]={x,0.0f,z};
    VehicleGroundSample sample;
    vehicleGroundGridSample(&ground,position,&sample);
    vehicleGroundGridFree(&ground);
    if (sample.flags<0 || !isfinite(sample.height) || sample.height<=-9000.0f) return false;
    *height=sample.height;
    return true;
}
_Static_assert(sizeof(VehicleGroundSample)==28,"VehicleGroundSample size");
