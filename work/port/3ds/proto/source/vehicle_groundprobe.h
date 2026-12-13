#ifndef MSR_VEHICLE_GROUNDPROBE_H
#define MSR_VEHICLE_GROUNDPROBE_H
#include <stdint.h>
#include "vehicle_tyre.h"   /* VehicleGroundSample, the input of vehicleTyreWheel */
#include "collision.h"      /* CollisionGrid of the 3DS port */
/* Port of the wheel ground probe 0x8c09a2c4 (called by the tyre model 0x8c0e054c once per wheel, with the hub position) and a converter
 * that lets the 3DS collision grid (collision.h) supply the same result without the native mesh format.
 *
 * ORIGINAL SIGNATURE (SH-4 ABI): float probe(const float *pos r4, float *normalOut r5, uint32_t *rgbOut r6, int32_t *flagsOut r7,
 *                                           uint16_t *maskOut at [sp+0]) -> fr0.
 *   Only pos[0] and pos[2] are read. *flagsOut is stored -1 first thing.
 *   No track ([0x8c114898] == 0) or lookup disabled ([0x8c114894] != 0): normalOut = (0,1,0), return 0.0, nothing else is written.
 *   Otherwise the same hash-grid walk as the terrain lookup 0x8c099c2c (see vehicle_groundfollow.h): the point minus the origin
 *   (blob +0x0c, +0x10) times the inverse cell size (+0x18), truncated to (ix, iz), bucket (iz&15)*64+(ix&15)*4 of the 16x16 table at +0x1c,
 *   chain node key (iz<<16)|ix. Every triangle of the node is tested in order (z range a.z <= pz <= c.z, x range, three edge functions that
 *   must not disagree in sign); for each accepted triangle the outputs are overwritten, so the LAST accepted triangle wins. Return value
 *   is -10000.0 when no triangle covers the point (the outputs are then untouched except *flagsOut = -1).
 *   For an accepted triangle (vertices A B C, indices masked 0x7fff):
 *     u, v   barycentric weights of B and C relative to A in the xz plane (Cramer, divisor (bx-ax)(cz-az)-(bz-az)(cx-ax); when cz == az
 *            v is solved from the x row instead)
 *     height = ay + (by-ay)*u + (cy-ay)*v   (two FMACs, each a rounded multiply then a rounded add in the oracle)
 *     normal = unit normal of (B-A)x(C-A) flipped to point up (n.y < 0 negates the reciprocal length); stored x, y, z
 *     rgb    = colour word from the vertex colour table (4 bytes per vertex, table at blob +0x41c + 12*vertexCount where the vertex
 *              count is the i32 at blob +0x04). Each of bytes 0..2 is interpolated as c0 + (((c1-c0)*U)>>8) + (((c2-c0)*V)>>8) with
 *              U = trunc(u*255.0), V = trunc(v*255.0) (SH-4 FTRC saturating, 32 bit wrapping multiply, arithmetic shift), negative results
 *              clamped to 0, no upper clamp; the result word is byte2<<16 | byte1<<8 | byte0 (the top byte is 0)
 *     *flagsOut = the triangle's u16 surface id (triangle bytes +6), zero extended
 *     *maskOut  = u16, bit i = bit 15 of vertex index i of the triangle (the per-vertex flag): this is the value the tyre model keeps at
 *                 wheel+0x5c. The caller pre-sets that word to -1; a hit overwrites all 16 bits (cleared, then the three bits or'd in).
 * Nothing is bounds checked, like the original: the blob must be well formed (offsets relative so the same bytes work on 32 and 64 bit). */
float vehicleGroundProbe(const uint8_t *track,int32_t disabled,const float pos[3],float normalOut[3],uint32_t *rgbOut,int32_t *flagsOut,uint16_t *maskOut);

/* Same probe filling the VehicleGroundSample that vehicleTyreWheel consumes (the tyre stores sample.rgb at out[idx], sample.surf's low 16
 * bits at wheel+0x5c, uses normal and height). The surf word starts at 0xffff (the caller's -1 pre-set). A miss leaves normal (0,1,0),
 * rgb 0, flags -1, surf 0xffff, height -10000; no track gives height 0 with the same neutral fields. (On a miss the original leaves
 * the caller's normal/rgb buffers untouched; the tyre model never reads them then, so this is only a defined filler.) */
void vehicleGroundProbeSample(const uint8_t *track,int32_t disabled,const float pos[3],VehicleGroundSample *out);

/* ---- converter: 3DS collision grid -> probe ----
 * The 3DS grid (collision.h: vertices in local coordinates relative to originX/originZ, cells of cellSize (16) keyed by (x,z) with the
 * triangles that overlap them, u16 triangle flags, vertex indices whose bit 15 is the per vertex flag) holds exactly the data the native
 * probe reads, in another container. The converter keeps the native algorithm and bit exact results:
 *  - cell lookup: ix = trunc((pos.x-originX)*(1/cellSize)) like the native table (a point in the band (-cellSize, 0) therefore maps to cell
 *    0 where the native mesh would also look, not to the floor cell -1; no St James triangle lies there). A direct table over the cell
 *    bounding box replaces the hash chains (O(1), no collisions).
 *  - triangle order inside a cell is kept (last accepted wins), and the vertices of every triangle are re-sorted by ascending z (stable) with
 *    their raw index bits, because the native test requires a.z <= pz <= c.z; mask bit i then refers to the sorted position i.
 *  - surface id = the triangle's flags; rgb = the native interpolation of the optional vertex colour table (vehicle_groundcolour.h,
 *    loaded from the sidecar beside the grid), else the constant given at init (masked to 24 bits so it equals what the native colour
 *    interpolation returns for a constant table).
 * The grid carries no height ceiling: a pos.y is never read, as in the original, which keeps no road layer (qa/evidence/E9-stacked-roads.md). */
typedef struct {
    const CollisionGrid *grid;
    float originX,originZ,invCell;
    int32_t minCx,minCz,width,height;
    uint32_t *table;        /* width*height entries: cell index + 1, 0 = no cell; first of duplicate keys wins like a native chain */
    uint32_t rgb;
    uint8_t *colours;       /* NULL: constant rgb. Else 4 bytes (B, G, R, x) per triangle vertex index, owned by this struct (freed by
                             * vehicleGroundGridFree); copies of the struct (VehicleConfig.sharedGround) borrow it */
} VehicleGroundGrid;
/* Returns 0 on success; non zero (nothing allocated) for an empty grid or a cell bounding box above 4M entries. The grid must outlive g. */
int vehicleGroundGridInit(VehicleGroundGrid *g,const CollisionGrid *grid,uint32_t rgb);
void vehicleGroundGridFree(VehicleGroundGrid *g);
/* Chassis terrain lookup (0x8c099c2c) using the loaded grid and its triangle order. */
float vehicleGroundGridTerrain(const VehicleGroundGrid *g,const float pos[3],float normalOut[3],int32_t *surfaceOut);
/* Same contract and outputs as vehicleGroundProbe; g NULL or not initialised selects the no-track path. */
float vehicleGroundGridProbe(const VehicleGroundGrid *g,const float pos[3],float normalOut[3],uint32_t *rgbOut,int32_t *flagsOut,uint16_t *maskOut);
void vehicleGroundGridSample(const VehicleGroundGrid *g,const float pos[3],VehicleGroundSample *out);
/* 0x8c0ac8be, the car's ground colour at placement: probe under the four hubs (car+0x3b8 half track, +0x3bc/+0x3c0 axle z, in the car
 * basis) and store the per channel mean (>>2) with top byte 0xff at car+0x3d0. The main step (vehicle_mainstep.c) keeps it up to date
 * afterwards. A hub with no ground keeps the car's current bytes (the original reads an unwritten stack word there). Does nothing for a
 * NULL or uninitialised grid, like the original with no track. */
void vehicleGroundCarColour(const VehicleGroundGrid *g,uint8_t *car);
/* The renderer's face colour 0xAARRGGBB for this car: car+0x3d0 when the grid carries real colours and the word has been written,
 * else white (so a pack without the colour sidecar renders exactly as before). */
uint32_t vehicleGroundCarFace(const VehicleGroundGrid *g,const uint8_t *car);
/* Single start probe for pack preparation. Uses the same grid order as vehicleSimInit. */
bool vehicleGroundStartHeight(const CollisionGrid *grid,float x,float z,float *height);
#endif
