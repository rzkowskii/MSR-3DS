#ifndef MSR_AIDRIVER_TRACK_H
#define MSR_AIDRIVER_TRACK_H
/* Per-tick AI path-segment tracker 0x8c0a4346 and its crossing test 0x8c0a39c8.
 * For every car in the progress order table (0x8c548994, 1-based) it advances or backs up the
 * current/previous segment pointers A+0x04/A+0x08 until the car lies between the two segments'
 * cross-lines, then sets the lane value A+0x10 (0x8c09d9d4) and lane tag A+0x132, and calls the
 * steering-target logic 0x8c0a358c, the progress update 0x8c0a34bc and 0x8c09fc36.
 * Those three and the junction handler 0x8c0a417a (segment +0x20 != 0) are NOT ported: the
 * caller passes hooks (NULL = skip), exactly where the original calls them. */
#include <stdint.h>
#include "aidriver_path.h"

typedef struct AiTrackHooks {
    void (*junction)(void *ctx, uint8_t *A);                     /* 0x8c0a417a(A) */
    void (*target)(void *ctx, uint8_t *A, float prev, float cur); /* 0x8c0a358c(A, 1, prev, cur) */
    void (*progress)(void *ctx, uint8_t *A, float progress);     /* 0x8c0a34bc(A, A+0x38 at entry) */
    void (*after)(void *ctx, uint8_t *A);                        /* 0x8c09fc36(A) */
    void *ctx;
} AiTrackHooks;

/* 0x8c0a39c8: signed distance of (x,z) past the segment's cross-line, along (sin h, -cos h). */
float aiPathCrossing(const uint8_t *seg, float x, float z);

/* 0x8c0a4346. order[1..carCount] are the AI blocks (0x144 bytes) in table order; laneScale[k]
 * is the float at 0x8c1a2b28 + k*0x28c (driver record +0x44) for car index k = (s8)A[0x121]. */
void aiTrackerStep(const AiPath *path, uint8_t *const *order, int32_t carCount,
                   const float *laneScale, const AiTrackHooks *hooks);
#endif
