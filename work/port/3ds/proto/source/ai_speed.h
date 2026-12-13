#ifndef MSR_AI_SPEED_H
#define MSR_AI_SPEED_H
/* Cluster "speed": the per-segment target speeds (segment +0x2c..+0x43, one word per car slot).
 * They are zero on disc; the route load computes them (see notes/speed.md):
 *   0x8c076864  walks the records that follow the route container in the area slot
 *   0x8c0766a4  copies one record's authored speeds into the segment words
 *   0x8c0ae9a2  grip and AI load parameters for the area and the rain level
 *   0x8c0ae62c  profile from line curvature over the main line and every branch (0x8c0ae686)
 * 0x8c0ae62c overwrites the authored words, except that on an open branch the smoothing of
 * segments 1 and n-2 reads the two end words as the previous pass left them.
 * Link with aimem.c, ai_roster.c (0x8c095a28), proto aidriver_math.c and aibrain_math.c. */
#include "aimem.h"

#define AI_SPEED_MAX_SEGS 1024   /* the original smooths in a 1024 float stack buffer */

/* What 0x8c0766a4 / 0x8c076864 report (the original prints and carries on). */
#define AI_SPEED_COUNT_MISMATCH 1u  /* a record's entry length differs from the segment count */
#define AI_SPEED_NO_IDENT       2u  /* a car has no entry: the last entry's speeds are used */
#define AI_SPEED_NO_ENTRY       4u  /* no usable entry: 3.0 */

void ai_8c0ae9a2(AiMem *m);
/* r4 = first segment, r5 = segment count, r6 = 1 closed (main line), 0 open (branch) */
void ai_8c0ae686(AiMem *m, uint32_t base, int32_t n, uint32_t closed);
void ai_8c0ae62c(AiMem *m);
/* r4 = first segment, r5 = record body (u32 entry length, then entries), r6 = bytes of the body,
 * r7 = segment count of the line. Returns AI_SPEED_* bits (port only). */
uint32_t ai_8c0766a4(AiMem *m, uint32_t segs, uint32_t body, int32_t len, int32_t count);
/* r4 = the last word of the route container; the records follow it. Needs the loaded route, the
 * car count G+0xb4, D+0 of every car and the car definition's Ident pointer (+8). Returns the
 * number of records processed; *warn (may be NULL) collects AI_SPEED_* bits (port only). */
int32_t ai_8c076864(AiMem *m, uint32_t data, uint32_t *warn);
#endif
