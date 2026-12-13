#ifndef MSR_AI_LINE_H
#define MSR_AI_LINE_H
/* Cluster "line": AI line setup of one opponent. See notes/line.md.
 * `a` is the retail address of the per-car AI block. `fr15` is an INPUT: 0x8c0a12a4 reads the
 * callee-saved register fr15 that it never sets, so it sees whatever the caller of
 * 0x8c0a18e8 held there. It only matters when the byte a+0x120 is nonzero. */
#include "aimem.h"

uint32_t ai_8c0a0fc6(AiMem *m, uint32_t seg, float dist);
uint32_t ai_8c0a11e2(AiMem *m, uint32_t a, float lateral);
void ai_8c0a12a4(AiMem *m, uint32_t a, float fr15);
void ai_8c0a161e(AiMem *m, uint32_t a);
void ai_8c0a1708(AiMem *m, uint32_t a, uint32_t r5, uint32_t seg, float x, float z);
void ai_8c0a18e8(AiMem *m, uint32_t a, float fr15);

/* Track tracker, tail-called by 0x8c0a161e (not part of this file). */
void ai_8c0a07e8(AiMem *m, uint32_t a);
#endif
