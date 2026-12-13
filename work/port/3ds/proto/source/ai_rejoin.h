#ifndef MSR_AI_REJOIN_H
#define MSR_AI_REJOIN_H
/* Cluster "rejoin": line rejoin and stuck recovery of the original AI. See notes/rejoin.md.
 * `fr15` is an INPUT: 0x8c0a3f38 and 0x8c0a4596 never set the callee-saved register fr15 but
 * call 0x8c0a18e8, which hands it to 0x8c0a12a4 (used only when byte A+0x120 is nonzero).
 * 0x8c0a50d0 sets fr15 = 0.0 itself, also for its call of 0x8c0a4596.
 * 0x8c0a3f98, 0x8c0a40e2, 0x8c0a4106 are blocks inside 0x8c0a3f38; 0x8c0a5500 and 0x8c0a5522
 * are blocks inside 0x8c0a50d0. They are not separate functions.
 * Link with aimem.c, ai_geom.c, ai_line.c and proto/source route_guard.c,
 * aidriver_{math,track,path}.c; -ffp-contract=off. */
#include "aimem.h"

/* Per-tick lane offset A+0xdc adjust, then line setup and heading probe, for order slots 1..n. */
void ai_8c0a3f38(AiMem *m, float fr15);
/* Resume from recovery state 3 when the car points along the line, else set full lock. */
void ai_8c0a4596(AiMem *m, uint32_t A, float fr15);
/* Stuck recovery of car i (0..5): route_guard.c rgStuckStep with the real callees. */
void ai_8c0a50d0(AiMem *m, uint32_t i);
#endif
