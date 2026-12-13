#ifndef MSR_CARPAIRS_STEP_H
#define MSR_CARPAIRS_STEP_H
#include <stdbool.h>
#include <stdint.h>
#include "collision.h"
#include "contact_solver.h"
/* Port of the original multi-body per-frame collision driver 0x8c09c214(list, pairs)
 * with car-versus-car contact: broadphase pair 0x8c09c3f0, substep 0x8c09c470,
 * all-pairs 0x8c09c596, may-interact 0x8c09ca0a (circle, OBB SAT 0x8c09cd2c, hull
 * edge test 0x8c09cbb6), closest-feature builder 0x8c09cfde, pair finish 0x8c09d2e0
 * (+ extents 0x8c09d65c), get-or-create pair contact 0x8c09d50a (lookup 0x8c09d5b6,
 * alloc 0x8c09d590, hash insert 0x8c09d54a), register 0x8c09d1de, stale purge
 * 0x8c09d600, list sort 0x8c09d226, bounds 0x8c09d268/0x8c09d292, pose 0x8c09cc7c,
 * hull 0x8c09cac0. Walls use the verified scan port (collision_wall.c) and the wall
 * contacts are allocated in the pool exactly as 0x8c0dfa64 does; the contact solver
 * 0x8c09c64e is the verified contact_solver.c port.
 *
 * The port works on a native-layout memory image: bodies (stride/layout of the
 * 0x8c5478f8 body records, 0xe0 bytes), shapes (count + 8 local vertices), the list
 * head, the contact pool (pool+0 stamp, +4 free head, +0xc active list, +0x10 hash[64],
 * +0x2190 max count, +0x2194 position gain, +0x2198 contact-body list) and contact
 * nodes. Pointers inside the image are 32-bit native addresses; image[a-base] holds
 * address a. This keeps every byte the original writes (including links, stamps,
 * stale fields of recycled nodes) comparable with the original. */
typedef struct {
    uint8_t *image; uint32_t base,size;  /* native-layout memory image */
    uint32_t pool;                       /* pool address (native 0x8c545758) */
    const CollisionGrid *grid;           /* converted wall grid (0x8c5b82a0) */
    bool wallsDisabled;                  /* global 0x8c114894 != 0 */
    bool speedWeights; float speedWeight;/* globals 0x8c114904 (0) / 0x8c114908 (10.0) */
    float focusX,focusZ;                 /* body array 0x8c5478f8 +4/+8, read by df5f8 */
    uint32_t maxSubsteps;                /* safety cap (0 = none); exceeding it faults */
    /* globals the original writes: */
    float substepSize;                   /* 0x8c1148f0 = 0.375 */
    int32_t substepBias;                 /* 0x8c1148f4 = 1 */
    float angularGain;                   /* 0x8c1148f8, solver gain; unchanged if no response */
    float gridFocusX,gridFocusZ;         /* 0x8c5b82a4 / 0x8c5b82a8 (df5f8) */
} CarpairsWorld;
typedef struct {
    uint32_t substeps,wallContacts,pairContacts,pairsTested,rejected;
} CarpairsResult;
/* Runs one frame for the body list whose head (first-body pointer at +0) is at
 * address list. pairs mirrors the driver's second argument. Returns false on input
 * the original cannot run (address outside the image, hull count outside 3..8,
 * nonfinite wall geometry) or where it would hang (empty contact pool, null body in
 * the closest-feature builder) or exceed maxSubsteps. The image may then be partly
 * updated: callers that need a transaction keep a copy. Wall edges the wall port
 * cannot represent are counted in rejected and skipped (the original would allocate
 * a NaN contact for them). */
bool carpairsStep(CarpairsWorld *world,uint32_t list,bool pairs,CarpairsResult *result);
#endif
