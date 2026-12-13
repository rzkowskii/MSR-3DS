#ifndef MSR_COLLISION_STEP_H
#define MSR_COLLISION_STEP_H
#include "collision_wall.h"
#include "contact_solver.h"
/* Port of the original per-frame driver 0x8c09c214 (pairs disabled, one body: the
 * per-body call from 0x8c03be7c) with substep 0x8c09c470, pose advance 0x8c09cc7c,
 * pose save/restore 0x8c09d6ba/0x8c09d6dc and displacement bound 0x8c09d268.
 * Car-vs-car pairs (0x8c09c3f0/0x8c09c596) are not ported. Native offsets in comments. */
typedef struct {
    ContactSolverBody solver;      /* +0x04.. (position, velocity, spin, weights, flags, record) */
    float orientationCos,orientationSin; /* +0x0c / +0x10; the wall builder also reads velocity (+0x14/+0x18) as its reference point */
    float aux20,aux24,aux28,aux2c; /* +0x20..+0x2c written each substep (-(vx*0.05), 0, 1e7|1, 0) */
    float aabbMinX,aabbMinZ,aabbMaxX,aabbMaxZ; /* +0x34/+0x38/+0x3c/+0x40 */
    float extentX,extentZ;         /* +0x44 / +0x48 half extents */
    float radius;                  /* +0x4c */
    float baseWeight;              /* +0x58 */
    uint8_t contactCount;          /* +0x5d: contacts registered in the last substep */
    uint8_t pending;               /* +0x5f: 1 = no wall found yet (skip build) */
    float savedX,savedZ,savedCos,savedSin; /* +0xd8/+0xdc/+0xd0/+0xd4 */
    uint32_t hullCount;            /* local hull (shape+4..): 3..8 vertices */
    ContactPoint hull[8];
    ContactPoint hullWorld[8];     /* +0x88: world hull, rebuilt by every scan (left from the last one) */
} CollisionStepBody;
typedef struct { uint32_t substeps,contacts,rejected; bool touched; } CollisionStepResult;
/* Runs one frame for one body. Fails (body unchanged) on invalid hull or grid input. */
bool collisionStep(CollisionStepBody *body,const CollisionGrid *grid,bool wallsDisabled,CollisionStepResult *result);
#endif
