#ifndef MSR_AI_SETUP_H
#define MSR_AI_SETUP_H
/* Composition layer (lane ai-brain, tag glue): the retail entry points whose verified ports are
 * struct style (proto aibrain, aidriver_step, aidriver_rank, airubber, route_guard), exposed on
 * the AiMem retail address space, plus 0x8c0a3a2c / 0x8c0a3d30 / 0x8c0a4f6c. See notes/glue.md. */
#include "aimem.h"

void ai_8c0a336e(AiMem *m);                     /* race position sort */
void ai_8c0a4f00(AiMem *m);                     /* pedal fix-ups */
void ai_8c0a5010(AiMem *m);                     /* contact counter debounce */
void ai_8c0a3a2c(AiMem *m, uint32_t A);         /* place a block on the race line */
void ai_8c0a3d30(AiMem *m, uint32_t i);         /* per-car AI init */
/* The brain tick. fr15 is the live callee-saved register of the caller, handed to 0x8c0a3f38;
 * the retail value is 1.0 (set by the main function 0x8c010210). */
void ai_8c0a4f6c(AiMem *m, float fr15);
void ai_8c0a5538(AiMem *m, uint32_t car, uint32_t i); /* r4 = car record address, r5 = index */
void ai_8c07e900(AiMem *m);                     /* race order and gaps (single player) */
void ai_8c07ebec(AiMem *m);                     /* rubber band */
void ai_8c0a5752(AiMem *m, uint32_t i);         /* hand car i to the AI */
#endif
