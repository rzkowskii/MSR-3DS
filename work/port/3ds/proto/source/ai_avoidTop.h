#ifndef MSR_AI_AVOIDTOP_H
#define MSR_AI_AVOIDTOP_H
/* Per-frame avoidance/overtaking pass of the retail AI (MSR.BIN). See notes/avoidTop.md.
 * fr11in is the caller's fr11. The original leaves it in the register for ai_8c0a1d4c, which
 * reads it only when the tested lane equals the car's own A+0x3c and no car behind is within
 * range; pass 0 when it is unknown. */
#include "aimem.h"

/* A overtakes B: picks a free lateral lane beside B and requests it (ai_8c0a2388). */
void ai_8c0a2c90(AiMem *m, uint32_t A, uint32_t B, float fr11in);
/* Loop over order slots 1..car count: brake / overtake handling for every AI car. */
void ai_8c0a3154(AiMem *m, float fr11in);
#endif
