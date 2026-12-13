#ifndef MSR_WALLQUERY_CORE_H
#define MSR_WALLQUERY_CORE_H
/* Internal: the part of 0x8c09ae6e shared by the native blob walk (wallquery_native.c) and the collision grid converter
 * (wallquery_grid.c). Not a public interface. */
#include "wallquery.h"
typedef struct {
    float px,py,pz;              /* rectangle centre, grid local (pos - origin); py is pos y */
    float dx,dz,hx,hz;           /* re-normalised heading, half extents across (x) and along (z) */
    float minX,maxX,minZ,maxZ;   /* axis aligned bound of the rectangle (grid local) */
    float ox,oz;                 /* grid origin (added back to the hit point) */
    float posY;                  /* pos[1] bit copy */
    int32_t result;
    WallQueryOut *out;
} WallQueryState;
/* Normalises the heading, computes the bound and the cell window (ix0..ix1, iz0..iz1 after the 0..4 span clamp). */
void wallQueryBegin(WallQueryState *q,float ox,float oz,float invCell,const float pos[3],WallQueryOut *out,
                    float dx,float dz,float halfX,float halfZ,int32_t win[4]);
/* One edge record of a cell (va, vb: 12 byte vertex records, grid local). */
void wallQueryEdge(WallQueryState *q,const uint8_t *va,const uint8_t *vb,uint32_t flags);
/* Final normalisation of the accumulated normal; returns the result bits. */
int32_t wallQueryEnd(WallQueryState *q);
/* Zeroes out+0x1c..+0x24 like the entry of the original. */
void wallQueryZeroNormal(WallQueryOut *out);
#endif
