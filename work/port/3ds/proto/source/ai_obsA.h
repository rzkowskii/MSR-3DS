#ifndef MSR_AI_OBSA_H
#define MSR_AI_OBSA_H
/* Overtake leaves, part A (callees of 0x8c09f0ee). All are leaf functions.
 * 'car' = per-car AI block, 'seg' = retail address of a 68-byte AI-spline segment. */
#include "aimem.h"

void ai_8c09e3d2(AiMem *m, uint32_t car, uint32_t seg);
void ai_8c09e4ba(AiMem *m, uint32_t car, float decel);
void ai_8c09e794(AiMem *m, uint32_t car);
/* returns 1 or 0xffffffff (-1) */
uint32_t ai_8c09e97a(AiMem *m, uint32_t seg, float range);
/* returns 1 or 0 */
uint32_t ai_8c09ea94(AiMem *m, uint32_t seg, float range);
#endif
