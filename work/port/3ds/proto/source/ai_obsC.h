#ifndef MSR_AI_OBSC_H
#define MSR_AI_OBSC_H
/* Obstacle scan (lane ai-brain, tag obsC). See notes/obsC.md.
 * Link with aimem.c, ai_geom.c, ai_obsA.c, ai_obsB.c, proto aidriver_math.c and aidriver_track.c.
 * 0x8c09e908 and 0x8c09e966 are not functions: both lie inside 0x8c09e800. */
#include "aimem.h"

/* 'car' = per-car AI block. Acts on the state byte car+0x12c (2, 3, 4, 11). */
void ai_8c09e800(AiMem *m, uint32_t car);
#endif
