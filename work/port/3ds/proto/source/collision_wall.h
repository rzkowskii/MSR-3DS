#ifndef MSR_COLLISION_WALL_H
#define MSR_COLLISION_WALL_H
#include "collision.h"
#include "contact_wall.h"
/* Port of original wall scan 0x8c0df6f8 with per-cell edge walk 0x8c0df7e0 and cell
 * lookup 0x8c0df508, over the converted collision grid (cell edges in source order,
 * the two native edge groups concatenated; flags bit 0 is edge.unknownA & 1).
 * Visits grid cells z-outer/x-inner over the body's radius square, tests each enabled
 * edge with the verified polygon test (0x8c0df8d0) and, when build is set, builds a wall
 * contact (0x8c0dfa64) per overlapping edge in visiting order. An edge listed in several
 * cells is tested once per cell. */
typedef struct {
    uint32_t cells,edges,overlaps,built,rejected;
    bool hit;                 /* native return value: any overlap */
} CollisionWallScan;
/* disabled mirrors global 0x8c114894 != 0 (scan returns 0). reference is body +0x14/+0x18.
 * Contacts beyond capacity are counted as rejected. Negative cell coordinates have no
 * stored cells (native key lookup cannot match them), so they are skipped. */
bool collisionWallScan(const CollisionGrid *grid,const ContactPolygon *body,ContactPoint reference,
                         float radius,bool disabled,bool build,ContactWall *out,uint32_t capacity,
                         CollisionWallScan *result);
#endif
