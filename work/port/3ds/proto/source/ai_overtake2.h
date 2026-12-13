#ifndef MSR_AI_OVERTAKE2_H
#define MSR_AI_OVERTAKE2_H
/* Look-ahead speed / obstacle / pedal update for every AI block (lane ai-brain, tag overtake2).
 * See notes/overtake2.md. Link with aimem.c, ai_obsA.c, ai_obsB.c, ai_obsC.c, ai_geom.c and
 * proto aidriver_math.c, aidriver_track.c. */
#include "aimem.h"

/* 0x8c09f0ee..0x8c09fbe2: no arguments; loops over all *(s32*)0x8c1860f8 cars. */
void ai_8c09f0ee(AiMem *m);
#endif
