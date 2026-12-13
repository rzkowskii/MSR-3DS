#ifndef MSR_AI_DECIDE_H
#define MSR_AI_DECIDE_H
/* AI decision tree of MSR.BIN. */
#include "aimem.h"

/* 0x8c0a4be8(): per-tick update of every AI block (0..carCount-1): car state copy, speed,
 * headings, pedal history, curvature gain, then the state machine for non-zero states. */
void ai_8c0a4be8(AiMem *m);
/* 0x8c0a47b4(r4=A): state machine for A+0x12c == 2, 3, 4, 11. */
void ai_8c0a47b4(AiMem *m, uint32_t A);
#endif
