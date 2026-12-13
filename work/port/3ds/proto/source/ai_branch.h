#ifndef MSR_AI_BRANCH_H
#define MSR_AI_BRANCH_H
/* AI route loading: chunk walkers, the loader 0x8c0a6544, the link pass 0x8c0a64ba, the branch
 * linker 0x8c0a5cae (with its tail 0x8c0a6478) and the corner pass 0x8c0a59c8 (main line and
 * branches). All state lives at retail addresses (aimem.h). See notes/branch.md. */
#include "aimem.h"

/* Chunk tree walkers. A zero chunk argument selects the default root *0x8c53b378 (not in
 * 0x8c07385a, which returns 0 for it). All return a retail address or 0. */
uint32_t ai_8c0735e8(AiMem *m, uint32_t chunk, uint32_t kind);  /* first of kind, from chunk   */
uint32_t ai_8c07365e(AiMem *m, uint32_t chunk, uint32_t kind);  /* same, skipping chunk itself */
uint32_t ai_8c0736de(AiMem *m, uint32_t chunk);                 /* payload address             */
uint32_t ai_8c07385a(AiMem *m, uint32_t chunk, uint32_t kind);  /* search the children         */

/* Side-of-segment test: segment (x0,z0)->(x1,z1), point (px,pz); returns (int16)area > 0. */
uint32_t ai_8c0a3f08(AiMem *m, float x0, float z0, float x1, float z1, float px, float pz);
/* Clears the junction table (5 words of each 24-byte entry) and main +0x20, sets main +0x24.
 * Does nothing while the u16 0x8c548a44 is zero. */
void ai_8c0a64ba(AiMem *m);
/* Corner flags (+0x2a) of the main line, then of the *(s16)0x8c548af0 branches. */
void ai_8c0a59c8(AiMem *m);
/* Branch linker. slot indexes the branch pointer table 0x8c5489d4, junction (1-based, item
 * payload s16 +6) selects the two junction table entries, number (payload s16 +4) is unused,
 * data points at {s32 count; 68-byte segments}.
 * Returns 0, or -1 if a segment search can never end (the original would hang). */
int32_t ai_8c0a5cae(AiMem *m, uint32_t slot, int32_t junction, int32_t number, uint32_t data);
/* Whole loader; the route container is the chunk at *0x8c53b4e4. Returns AI_ROUTE_*. */
int32_t ai_8c0a6544(AiMem *m);

#define AI_ROUTE_OK      0
#define AI_ROUTE_NONE   (-1) /* no AI spline (the original prints and returns)             */
#define AI_ROUTE_BAD    (-2) /* input the original would hang or corrupt its stack on      */
#define AI_ROUTE_FAULT  (-3) /* an address outside the mapped regions was touched          */

/* ---- host / 3DS convenience: raw container in, fully linked path out ---- */
#define AI_ROUTE_CARSTRIDE 0x508
typedef struct {
    AiMem mem;
    uint8_t table[0x1e0];      /* 0x8c547e3c junction table (20 x 24 bytes)               */
    uint8_t globals[0x160];    /* 0x8c548994 AI globals up to 0x8c548af4                  */
    uint8_t handle[4];         /* 0x8c53b4e4 container address                            */
    uint8_t defRoot[4];        /* 0x8c53b378                                              */
    uint8_t carCount[4];       /* 0x8c1860f8                                              */
    uint8_t tune[12];          /* 0x8c11496c float, 0x8c114970 s32                        */
    uint8_t err[4];            /* 0x8c545754 maths errno word                             */
} AiRoute;

/* Loads and links the container (raw kind-0x22 chunk, 4-byte aligned, modified in place).
 * addr is the 32-bit address the records' pointers use: (uint32_t)(uintptr_t)container on the
 * 3DS, and it must not overlap the retail ranges above (0x8c11496c..0x8c548af4; 3DS addresses
 * never do). carCount > 0 also runs the loader's default grid placement into cars
 * (carCount * 0x508 bytes, retail 0x8c51f79c); pass 0, NULL to skip it. */
int32_t aiRouteLoad(AiRoute *r, uint8_t *container, uint32_t size, uint32_t addr,
                    int32_t carCount, uint8_t *cars);
#endif
