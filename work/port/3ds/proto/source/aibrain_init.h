#ifndef MSR_AIBRAIN_INIT_H
#define MSR_AIBRAIN_INIT_H
/* Per-car AI init at race start: 0x8c0a3d30(i) and its placement 0x8c0a3a2c(A).
 * 0x8c0a3a2c finds the nearest main-line segment whose heading is within 1024/4096 of the car
 * heading A+0x78, steps past it when the car is already beyond its cross-line, links A+4/A+8,
 * sets the lane-word pointer A+0x108 and calls 0x8c0a18e8, 0x8c0a358c, 0x8c0a34bc (ported,
 * aibrain.c) and 0x8c09fc36. 0x8c0a18e8, 0x8c0a358c and 0x8c09fc36 are not ported yet; the
 * caller passes hooks (NULL = skip) at the exact call sites. */
#include <stdint.h>
#include "aibrain.h"
#include "aidriver_path.h"

typedef struct {
    void (*lineSetup)(void *ctx, uint8_t *A);                  /* 0x8c0a18e8(A) */
    void (*target)(void *ctx, uint8_t *A, int32_t mode, float prevCross, float curCross); /* 0x8c0a358c(A, 0, fr4, fr5) */
    void (*after)(void *ctx, uint8_t *A);                      /* 0x8c09fc36(A) */
    void *ctx;
} AiInitHooks;

typedef struct {
    AiBrainWorld *b;           /* blocks, globals (segment base/count, lists, tunables) */
    const AiPath *path;        /* maps the segment addresses in the globals and A+4/A+8 */
    uint8_t *cars[AIB_MAXC];   /* car records (0x508), by car index */
    AiInitHooks hooks;
} AiInitWorld;

void aiBrainPlaceOnLine(AiInitWorld *w, int32_t i); /* 0x8c0a3a2c(A_i) */
void aiBrainInitCar(AiInitWorld *w, int32_t i);     /* 0x8c0a3d30(i) */
#endif
