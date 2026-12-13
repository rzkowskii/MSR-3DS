#ifndef MSR_AI_OBSB_H
#define MSR_AI_OBSB_H
/* Overtake leaves, part B. All are leaf functions. 'car'/'other'/'target' = per-car AI blocks,
 * 'seg' = retail address of a 68-byte AI-spline segment. */
#include "aimem.h"

/* pedal ramps; 'flag' is used as a signed byte (only zero/non-zero matters) */
void ai_8c09ecea(AiMem *m, uint32_t car, uint32_t flag);
void ai_8c09ef22(AiMem *m, uint32_t car, uint32_t flag);
void ai_8c0a1190(AiMem *m, uint32_t car);
/* path length (x/z) from the car position through its segment up to 'target' */
float ai_8c09efe4(AiMem *m, uint32_t car, uint32_t target);
/* returns (int32)other->0xec */
uint32_t ai_8c09fca4(AiMem *m, uint32_t car, uint32_t other);
/* may make 'other' the overtake target car->0x0c; f4 -> car->0xe8, f5 -> car->0xe4 */
void ai_8c09fcf8(AiMem *m, uint32_t car, uint32_t other, float f4, float f5);
/* 1 or 0: is there more than 1.0 of room beside 'other' ten segments ahead */
uint32_t ai_8c09fd66(AiMem *m, uint32_t car, uint32_t other);
#endif
