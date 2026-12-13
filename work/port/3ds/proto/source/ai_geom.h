#ifndef MSR_AI_GEOM_H
#define MSR_AI_GEOM_H
/* Probe / geometry cluster of the original AI (lane ai-brain, tag geom). See notes/geom.md.
 * Link with aimem.c, proto/source/aidriver_math.c and aidriver_track.c (aiPathCrossing). */
#include "aimem.h"

float    ai_8c02bfb6(AiMem *m, uint32_t a, uint32_t b);                    /* dot of two vec3 */
void     ai_8c0977a4(AiMem *m, uint32_t out, uint32_t rows, uint32_t vec); /* 3 rows (stride 16) . vec */
/* Runtime division helpers. Retail register order is r1 = dividend, r0 = divisor. */
uint32_t ai_8c0987d4(AiMem *m, uint32_t dividend, uint32_t divisor);       /* signed */
uint32_t ai_8c098888(AiMem *m, uint32_t dividend, uint32_t divisor);       /* unsigned */
void     ai_8c0a412e(AiMem *m, uint32_t A);                                /* enter a branch segment */
void     ai_8c0a07e8(AiMem *m, uint32_t A);                                /* re-find the path segment */
void     ai_8c0a0cda(AiMem *m, uint32_t A);                                /* heading / steering probe */
/* Wall-grid xz ray cast. Returns 0 or 1; on 1 stores the hit distance to `out`. */
uint32_t ai_8c09bdb4(AiMem *m, uint32_t origin, uint32_t dir, uint32_t out, float len);
/* Same, for callers whose vectors are C locals (the original passes stack addresses).
 * Signature fits RgStuckHooks.ray with ctx = AiMem*. *out is written only on a hit. */
int      aiGeomRay(void *aiMem, const float origin[3], const float dir[3], float *out, float len);
#endif
