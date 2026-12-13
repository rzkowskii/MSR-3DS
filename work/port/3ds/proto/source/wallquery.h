#ifndef MSR_WALLQUERY_H
#define MSR_WALLQUERY_H
#include <stddef.h>
#include <stdint.h>
#include "collision.h"
#include "vehicle_wallprobe.h"
/* Port of the track wall query 0x8c09ae6e (3198 bytes, ends at the rts 0x8c09bae8) and its helpers:
 *   0x8c09baec point outcode of the oriented rectangle      -> static in wallquery_native.c
 *   0x8c09adc0 clip a segment to a slab |(p-c).u| <= h      -> static in wallquery_native.c
 *   0x8c02bfdc normalise a 3 vector (FIPR, FSQRT, 1/x)      -> static in wallquery_native.c
 * Not ported: 0x8c02b3ac (a 2D debug line drawer). It is only called when the debug word 0x8c114890 is non zero, or when
 * the word 0x8c1148a4 equals 2 (static image: 0x00000000 and 0xffffffff, no writer of either was found), and its results
 * are never read back by the query, so the port behaves as the shipped game (the check runs debug cases too).
 *
 * What the query computes (decoded from the disassembly, verified against the oracle, see qa/WALLQUERY.md):
 * an oriented rectangle (centre pos x/z, heading (dx,dz) re-normalised without epsilon, half extents halfX across and
 * halfZ along) is tested against the track's wall edges. The axis aligned bound of the rectangle selects at most 5x5
 * grid cells (span clamped to 0..4 from the minimum cell, FTRC truncation, not floor). Each cell's edge list
 * (node + 24 + 8 * triangleCount; two counts node+12 and node+16 walked back to back) is filtered by the z range, the x
 * range, a straddle test of the edge line against the rectangle, and the outcodes of the two end points. Hit edges
 * set the result bits:
 *   edge flag bit 0 set   ("solid"):     ignored once bit 0 of the result is set; otherwise result |= 2
 *   edge flag bit 0 clear ("soft"):      clears bit 1 of the result and the accumulated normal; result |= 1
 * so the result is 0, 1 or 2 (3 is impossible); the car probe uses only the exact value 2.
 * For every hit edge (out != NULL): out+0 = the edge flags word, the edge unit normal (z extent, -x extent), turned
 * towards the rectangle centre for soft edges and negated when edge flag bit 1 is set, is added to out+0x1c/+0x24,
 * out+0x20 = 0, the two edge end points (grid local) are copied to out+0x2c/+0x38, the segment is clipped to the
 * rectangle (along slab first, then across slab) and its midpoint plus the grid origin is the hit point out+4/+0xc,
 * with out+8 = pos y. The last hit edge wins for the point; normals accumulate and are normalised at the end (a query
 * without any hit normalises (0,0,0) into NaN, as the original does).
 *
 * Arithmetic: every FMAC is a rounded multiply followed by a rounded add, FIPR is the oracle's exact IEEE sum (products
 * rounded, lanes 0..3 summed from 0), FSQRT and FDIV are IEEE. FTRC: see WALLQUERY_ORACLE_FTRC in wallquery_native.c.
 * The cell loops use 64 bit counters: the original loops forever when the last cell index is INT32_MAX (only reachable
 * with coordinates beyond 2^31 cells, NaN or +inf); the port then stops after the clamped span. */

/* The query output record at the native buffer address (r5); native byte offsets. */
typedef struct {
    uint32_t edgeFlags;          /* +0x00 flags word of the last hit edge */
    float point[3];              /* +0x04 hit point (world x/z, y = pos y) */
    uint8_t pad10[0x1c-0x10];    /* +0x10 never written */
    float normal[3];             /* +0x1c accumulated then normalised edge normal; zeroed on entry */
    uint8_t pad28[0x2c-0x28];    /* +0x28 never written */
    float edgeA[3];              /* +0x2c first end point of the last hit edge (grid local, raw copy) */
    float edgeB[3];              /* +0x38 second end point */
} WallQueryOut;                  /* sizeof == 0x44: the original writes nothing beyond +0x43 */
_Static_assert(offsetof(WallQueryOut,point)==0x04,"point");
_Static_assert(offsetof(WallQueryOut,normal)==0x1c,"normal");
_Static_assert(offsetof(WallQueryOut,edgeA)==0x2c,"edgeA");
_Static_assert(offsetof(WallQueryOut,edgeB)==0x38,"edgeB");
_Static_assert(sizeof(WallQueryOut)==0x44,"WallQueryOut size");

/* Native track blob (the pointer in 0x8c114898; `disabled` is the word 0x8c114894, non zero = no walls):
 * +0x0c origin x, +0x10 origin z, +0x18 inverse cell size, +0x1c 16x16 u32 bucket offsets (relative to the blob, row iz&15,
 * column ix&15), vertices at +0x41c (12 bytes, grid local), chain node: +0 i32 next (relative to the node, 0 ends),
 * +4 u32 key (iz<<16|ix, computed with 32 bit ix so a negative ix fills the upper half), +8 i32 triangle count,
 * +0x0c i32 first edge count, +0x10 i32 second edge count, +0x14 not read, +0x18 triangles (8 bytes, not read here),
 * then the edges: u16 vertex a, u16 vertex b (not masked), u32 flags.
 * Returns the result bits (0 when track is NULL or disabled != 0). out may be NULL (the original would write through it
 * anyway; the port then only returns the result). The blob is trusted like in the original (no bounds checks). */
int32_t wallQueryNative(const uint8_t *track,uint32_t disabled,const float pos[3],WallQueryOut *out,
                        float dx,float dz,float halfX,float halfZ);

/* The converter: the same query answered from the 3DS collision grid (collision.h). The grid keeps the original cell
 * order (bucket walk order), the triangle records and the edge records (a, b, unknownA, unknownB): the native edge flags
 * word is unknownA | unknownB << 16 and the two native edge lists are stored back to back, so the walk order is the
 * original one. Init builds a per bucket index of the cells (no copy of the geometry). */
typedef struct {
    const CollisionGrid *grid;
    uint32_t bucketStart[257];   /* cells of bucket b: order[bucketStart[b] .. bucketStart[b+1]) in grid order */
    uint32_t *order;
    float invCell;               /* 1 / cellSize (the pack stores exactly 1/16) */
} WallQueryGrid;
int wallQueryGridInit(WallQueryGrid *q,const CollisionGrid *grid);   /* 0 on success */
void wallQueryGridFree(WallQueryGrid *q);
int32_t wallQueryGrid(const WallQueryGrid *q,const float pos[3],WallQueryOut *out,float dx,float dz,float halfX,float halfZ);

/* Adapters with the VehicleWallQueryFn signature of vehicle_wallprobe.h. ctx is a WallQueryNativeCtx or a WallQueryGrid.
 * They run the query on a WallQueryOut and copy its point and normal into the hit record. */
typedef struct { const uint8_t *track; uint32_t disabled; } WallQueryNativeCtx;
int32_t wallQueryNativeFn(void *ctx,const float pos[3],float dx,float dz,float halfX,float halfZ,VehicleWallHit *hit);
int32_t wallQueryGridFn(void *ctx,const float pos[3],float dx,float dz,float halfX,float halfZ,VehicleWallHit *hit);
#endif
