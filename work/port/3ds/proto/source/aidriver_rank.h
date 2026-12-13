#ifndef MSR_AIDRIVER_RANK_H
#define MSR_AIDRIVER_RANK_H
/* Race order and gap tracker 0x8c07e900 (feeds the rubber band 0x8c07ebec, not ported here).
 * Reads each AI block's 1-based race position byte A+0x129 and progress float A+0x38, writes the
 * leader-first order list (G+0x1d9e8 = 0x8c1a3a2c) and per driver record D (0x8c1a2ae4, stride
 * 0x28c): +0x1f4 rank, +0x1fc previous rank, +0x200 time of the last rank change (the float at
 * 0x8c545718, read through 0x8c0982a0), +0x204/+0x208 car ahead/behind (-1 at the ends),
 * +0x20c/+0x210 progress gap to them (0 -> 0.01, negative -> + lap length 0x8c548a2c);
 * and the leader-to-last spread at G+0x1da00 (0x8c1a3a44). The tail call to 0x8c0be6ec when
 * G+0x2ee0 (0x8c188f24) is nonzero is NOT ported. */
#include <stdint.h>

#define AI_DRIVER_RECORD_SIZE 0x28c

typedef struct {
    uint8_t *blocks;          /* AI blocks, stride 0x144 */
    uint8_t *drivers;         /* driver records, stride 0x28c */
    int32_t carCount;         /* 0x8c1860f8 */
    int32_t order[6];         /* 0x8c1a3a2c */
    float spread;             /* 0x8c1a3a44 */
    float lapLength;          /* 0x8c548a2c */
    float clock;              /* 0x8c545718 */
} AiRankWorld;

void aiRaceOrderUpdate(AiRankWorld *w);
#endif
