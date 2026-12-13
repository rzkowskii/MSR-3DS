#ifndef MSR_AI_OVERTAKE1_H
#define MSR_AI_OVERTAKE1_H
/* Overtake / pass decision of the original AI (lane ai-brain, tag overtake1). See notes/overtake1.md.
 * Link with aimem.c, ai_obsB.c, ai_avoid.c, ai_line.c, ai_geom.c and proto aidriver_{math,track,path}.c.
 * fr11in: the caller's live fr11, only passed on to ai_8c0a1d4c (see ai_avoid.h); pass 0. */
#include "aimem.h"

/* 0x8c09fe14..0x8c09fe94: car A (AI block) may move 5.0 to the side of the nearby car B when
 * A+0xf4 > gap. Sets A+0xd8/+0xdc and rebuilds A's line. */
void ai_8c09fe14(AiMem *m, uint32_t a, uint32_t b, float gap, float fr11in);
/* 0x8c09ffca..0x8c0a0560: no arguments; for every order slot picks the car to pass (A+0x124,
 * A+0x0c) or the car close behind (A+0x126). */
void ai_8c09ffca(AiMem *m, float fr11in);
#endif
