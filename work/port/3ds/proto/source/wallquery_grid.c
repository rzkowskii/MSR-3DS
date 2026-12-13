#include "wallquery_core.h"
#include <stdlib.h>
#include <string.h>
/* Converter: 0x8c09ae6e answered from the 3DS collision grid (collision.h) with the same arithmetic (wallquery_core.h).
 * The native walk finds, for cell (ix, iz), the first node of bucket (iz&15, ix&15) whose stored key equals the 32 bit
 * value (iz<<16)|ix. The grid file keeps the cells in that bucket walk order with their i16 x/z, so the stored key of a grid
 * cell is (u16)x | (u16)z << 16 and the same first match is found here. */

int wallQueryGridInit(WallQueryGrid *q,const CollisionGrid *grid)
{
    memset(q,0,sizeof *q);
    if (!grid||!grid->cells||!grid->vertices||grid->cellSize==0.0f) return -1;
    q->grid=grid;q->invCell=1.0f/grid->cellSize;
    q->order=malloc(sizeof *q->order*(grid->cellCount?grid->cellCount:1));
    if (!q->order) return -1;
    uint32_t count[256]={0};
    for (uint32_t i=0;i<grid->cellCount;i++) count[((uint32_t)grid->cells[i].z&15u)*16u+((uint32_t)grid->cells[i].x&15u)]++;
    q->bucketStart[0]=0;
    for (int b=0;b<256;b++) q->bucketStart[b+1]=q->bucketStart[b]+count[b];
    uint32_t fill[256];memcpy(fill,q->bucketStart,sizeof fill);
    for (uint32_t i=0;i<grid->cellCount;i++) {
        uint32_t b=((uint32_t)grid->cells[i].z&15u)*16u+((uint32_t)grid->cells[i].x&15u);
        q->order[fill[b]++]=i;
    }
    return 0;
}

void wallQueryGridFree(WallQueryGrid *q){free(q->order);memset(q,0,sizeof *q);}

static const CollisionCell *find_cell(const WallQueryGrid *q,int32_t ix,int32_t iz)
{
    uint32_t b=((uint32_t)iz&15u)*16u+((uint32_t)ix&15u);
    uint32_t key=((uint32_t)iz<<16)|(uint32_t)ix;
    const CollisionCell *hit=0;
    for (uint32_t k=q->bucketStart[b];k<q->bucketStart[b+1];k++) {
        const CollisionCell *c=&q->grid->cells[q->order[k]];
        if (((uint32_t)(uint16_t)c->x|((uint32_t)(uint16_t)c->z<<16))==key) {hit=c;/*FIRST*/break;}
    }
    return hit;
}

int32_t wallQueryGrid(const WallQueryGrid *q,const float pos[3],WallQueryOut *out,float dx,float dz,float halfX,float halfZ)
{
    wallQueryZeroNormal(out);
    if (!q||!q->grid) return 0;
    const CollisionGrid *g=q->grid;
    WallQueryState s;int32_t w[4];
    wallQueryBegin(&s,g->originX,g->originZ,q->invCell,pos,out,dx,dz,halfX,halfZ,w);
    const uint8_t *vbase=(const uint8_t *)g->vertices;
    _Static_assert(sizeof(CollisionVertex)==12,"vertex record");
    for (int64_t iz=w[2];iz<=w[3];iz++) {
        for (int64_t ix=w[0];ix<=w[1];ix++) {
            const CollisionCell *c=find_cell(q,(int32_t)ix,(int32_t)iz);
            if (!c) continue;
            for (uint32_t k=0;k<c->edgeCount;k++) {
                const CollisionEdge *e=&c->edges[k];
                wallQueryEdge(&s,vbase+12*(uint32_t)e->a,vbase+12*(uint32_t)e->b,e->unknownA|((uint32_t)e->unknownB<<16));
            }
        }
    }
    return wallQueryEnd(&s);
}

static int32_t adapt(int32_t r,const WallQueryOut *o,VehicleWallHit *hit)
{
    memcpy(hit->point,o->point,12);memcpy(hit->normal,o->normal,12);
    return r;
}
int32_t wallQueryNativeFn(void *ctx,const float pos[3],float dx,float dz,float halfX,float halfZ,VehicleWallHit *hit)
{
    const WallQueryNativeCtx *c=ctx;WallQueryOut o;memset(&o,0,sizeof o);
    return adapt(wallQueryNative(c->track,c->disabled,pos,&o,dx,dz,halfX,halfZ),&o,hit);
}
int32_t wallQueryGridFn(void *ctx,const float pos[3],float dx,float dz,float halfX,float halfZ,VehicleWallHit *hit)
{
    WallQueryOut o;memset(&o,0,sizeof o);
    return adapt(wallQueryGrid((const WallQueryGrid *)ctx,pos,&o,dx,dz,halfX,halfZ),&o,hit);
}
