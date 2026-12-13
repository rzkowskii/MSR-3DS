#ifndef MSR_AI_AVOID_H
#define MSR_AI_AVOID_H
/* Neighbour / avoidance helpers of the retail AI (MSR.BIN). See notes/avoid.md.
 * A = AI block (0x144 bytes), i = 1-based slot in the progress order table 0x8c548994. */
#include "aimem.h"

/* Is lane offset `lane` free for order slot i? 1 = free, 0 = blocked.
 * fr11in: the caller's fr11. The original reads it only when lane == A+0x3c, no car behind is
 * within range and a car ahead is; pass 0 when it is unknown. */
uint32_t ai_8c0a1d4c(AiMem *m, uint32_t i, float lane, float fr11in);
void ai_8c0a2384(AiMem *m);                                    /* empty in retail */
void ai_8c0a2388(AiMem *m, uint32_t A, float lane);            /* request a lane offset */
uint32_t ai_8c0a25d8(AiMem *m, uint32_t A, float dist);        /* 1 = no bend within dist */
void ai_8c0a28c6(AiMem *m, uint32_t A);                        /* brake for the car at A+0xc */
/* Usable lateral offset over `dist` ahead; dir = +1 or -1. fr5in is returned (minus segment
 * +0x10) only for other dir values, which no caller found in MSR.BIN passes. */
float ai_8c0a2a90(AiMem *m, uint32_t A, uint32_t dir, float dist, float fr5in);
void ai_8c0a2be0(AiMem *m);                                    /* empty in retail */
uint32_t ai_8c0a3060(AiMem *m, uint32_t A);                    /* |A+0xd8 - A+0x3c| < 0.1 */
uint32_t ai_8c0a30c8(AiMem *m, uint32_t A);                    /* own lane open up to the A+0xc car */
#endif
