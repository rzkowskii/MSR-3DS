#ifndef MSR_CONTACT_SOLVER_H
#define MSR_CONTACT_SOLVER_H
#include <stdbool.h>
#include <stdint.h>
#include "contact_geometry.h"
/* Port of original contact solver 0x8c09c64e and its helpers pointVel 0x8c09ce46,
 * applyImpulse 0x8c09cdd4 and depenetrate 0x8c09d6fe. Field comments give native
 * body/contact offsets. Contacts are visited in list order, twice. */
typedef struct {
    ContactPoint position;       /* +0x04/+0x08 */
    ContactPoint velocity;       /* +0x14/+0x18 */
    float angularRate;           /* +0x1c */
    float inverseInertia;        /* +0x50 */
    float weight;                /* +0x54 */
    int8_t contactClass;         /* +0x5c: 4/5 as body A, 6/7 as body B */
    int8_t isStatic;             /* +0x60 */
    int8_t hitMask;              /* +0x62: 1 wall/static, 8 dynamic pair (last contact wins) */
    int8_t closingFlag;          /* +0x63: set on the faster-closing body of a pair */
    ContactPoint record;         /* +0x64/+0x68: contact point + 0.5*normal */
    ContactPoint recordNormal;   /* +0x6c/+0x70 */
} ContactSolverBody;
typedef struct {
    ContactSolverBody *a,*b;     /* +0x28 / +0x48; b==NULL is a wall, a may be NULL */
    ContactPoint pointA;         /* +0x10/+0x14 (world-space point as used by the solver) */
    ContactPoint pointB;         /* +0x30/+0x34 */
    float extentA,extentB;       /* +0x24 / +0x40 */
    ContactPoint normal;         /* +0x50/+0x54, pointing from A toward B/wall */
    float distanceSquared;       /* +0x60 */
    uint8_t inList;              /* +0x64, cleared on every visit */
} ContactSolverContact;
typedef struct {
    float positionGain;          /* pool+0x2194, 0.3 each frame in the original */
    bool speedWeights;           /* global 0x8c114904 != 0 (dormant debug tunable) */
    float speedWeight;           /* global 0x8c114908, 10.0 */
} ContactSolverParams;
/* *gain receives the angular gain the original stores in 0x8c1148f8 (0.5 wall/one body,
 * 0.4 pair) each time a response is applied; unchanged if none is applied. Transactional
 * behaviour is not provided: a zero summed weight yields inf/NaN exactly as the original. */
void contactSolve(ContactSolverContact *const *list,uint32_t count,const ContactSolverParams *params,float *gain);
#endif
