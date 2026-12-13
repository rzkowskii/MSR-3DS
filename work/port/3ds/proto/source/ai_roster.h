#ifndef MSR_AI_ROSTER_H
#define MSR_AI_ROSTER_H
/* Opponent roster: INI name resolution and race-start initialisation of the opponents.
 * Retail tables (G = 0x8c186044):
 *   cars      0x8c191c48 (G+0xbc04), stride 0x1bc, count G+0x1ca70
 *   opponents 0x8c19a408 (G+0x143c4), stride 20 {name, car, driver, colour, plate}, count G+0x1ca84
 *   races     0x8c19c410 (G+0x163cc), stride 0x28 {..., u8 nOpp @5, u32 *opp @0x20}, count G+0x1ca90
 *   setup     0x8c188da4 (G+0x2d60), stride 0x40, one per car
 *   drivers D 0x8c1a2ae4 (G+0x1caa0), stride 0x28c
 * "slice" functions are loops inside a larger retail function; the name is the first address of
 * the slice. */
#include "aimem.h"

uint32_t ai_8c098a70(AiMem *m, uint32_t a, uint32_t b);          /* strcmp */
uint32_t ai_8c099ba0(AiMem *m, uint32_t s);                      /* strlen */
uint32_t ai_8c02fcb0(AiMem *m, uint32_t dst, uint32_t src);      /* strcpy */
uint32_t ai_8c095a28(AiMem *m, uint32_t a, uint32_t b);          /* caseless mismatch count */
uint32_t ai_8c0133c2(AiMem *m, uint32_t name);                   /* opponent index, 0 if unknown */
uint32_t ai_8c01340e(AiMem *m, uint32_t name);                   /* opponent record address */
uint32_t ai_8c013d70(AiMem *m, uint32_t name);                   /* car index, 0 if unknown */
void     ai_8c013518(AiMem *m, uint32_t car, uint32_t colour, uint32_t out8);
uint32_t ai_8c0352d0(AiMem *m, uint32_t car, uint32_t wet, uint32_t night);
uint32_t ai_8c035368(AiMem *m, uint32_t style, uint32_t car);
uint32_t ai_8c035240(AiMem *m, uint32_t garage, uint32_t car);   /* roof style */
/* slice 0x8c015bcc..0x8c015c58: race `race`: opponent name pointers -> record pointers */
void     ai_8c015bcc(AiMem *m, uint32_t race);
/* slice 0x8c0161f2..0x8c0162a6: fill empty Car=, replace numeric Colour=. *stale is the sscanf
 * output word the original keeps on its stack (0 at first use in the port's tests). */
void     ai_8c0161f2(AiMem *m, uint32_t *stale);
/* slice 0x8c01c5fa..0x8c01c6dc: car count and setup entries of race entry `entry` */
void     ai_8c01c5fa(AiMem *m, uint32_t entry);
/* slice 0x8c012302..0x8c01235c: clear the six driver records */
void     ai_8c012302(AiMem *m);
/* slice 0x8c012808..0x8c012a52: setup entries -> driver records */
void     ai_8c012808(AiMem *m);
void     ai_8c07f1dc(AiMem *m);   /* rubber band parameters, D+0x44/+0x48 = 1; ends in af07c */
void     ai_8c0af07c(AiMem *m);   /* global boost reset */
#endif
