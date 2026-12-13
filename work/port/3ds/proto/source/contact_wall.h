#ifndef MSR_CONTACT_WALL_H
#define MSR_CONTACT_WALL_H
#include "contact_geometry.h"
/* Port of the arithmetic of original 0x8c0dfa64 (wall segment vs body polygon
 * manifold builder). Engine bookkeeping it also performs (pool allocation 0x8c09d590,
 * hash insert 0x8c09d54a, active-list link 0x8c09d1de) is not modelled.
 * Native bodies hold: position at +4/+8, a reference point at +0x14/+0x18 that
 * offsets the wall endpoints and the manifold centre, and a world polygon at
 * +0x88 (count read through the pointer at +0xc8). */
typedef struct {
    ContactPoint position,reference;
    uint32_t count;
    const ContactPoint *vertices; /* world-space polygon, source order */
} ContactWallBody;
typedef struct {
    ContactManifold manifold;       /* native object +0x10/+0x30/+0x50/+0x60 */
    float extentMin,extentMax;      /* +0x20/+0x24: polygon projection -0.5 / +0.5 */
    float wallMin,wallMax;          /* +0x40/+0x44: wall endpoints projected on normal */
} ContactWall;
/* Wall endpoints are (x,z) of the native 3-float records. Transactional: returns
 * false (leaving *out unchanged) for an empty polygon, a zero-length wall or edge,
 * or any nonfinite intermediate, where the native code would propagate NaN/Inf. */
bool contactWallBuild(ContactWall *out,const ContactWallBody *body,ContactPoint a,ContactPoint b);
#endif
