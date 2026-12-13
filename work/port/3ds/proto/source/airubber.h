#ifndef MSR_AIRUBBER_H
#define MSR_AIRUBBER_H
/* Opponent rubber band ("boost" scale), retail 0x8c07ebec with its leaves 0x8c07eb00,
 * 0x8c07eb70, 0x8c07ebce and the global boost 0x8c0af0e8. Racer records D keep their retail
 * layout (0x28c bytes, retail G+0x1caa0, G = 0x8c186044):
 *   D+0x00 model index (spec table, stride 0x1bc, rating float at +0x20)
 *   D+0x04 nonzero = target not written (human / external; also marks the player for af0e8)
 *   D+0x2c start release delay (af0e8 reads car 0's)
 *   D+0x44 smoothed boost (cap 0x8c114680 = 1.6), D+0x48 target
 *   D+0x204/+0x208 car ahead/behind, D+0x20c/+0x210 gaps (from 0x8c07e900)
 * The consumer of D+0x44 is 0x8c0ab7b8 (handling); not part of this port. */
#include <stdint.h>

#define AIR_REC  0x28c
#define AIR_SPEC 0x1bc

typedef struct {
    uint8_t *rec;          /* racer records */
    const uint8_t *spec;   /* model spec table (G+0xbc04) */
    const uint8_t *blocks; /* AI blocks (0x144 each), for af0e8's +0x121 car index */
    uint32_t blocksAddr;   /* retail-form address of blocks[0] */
    uint32_t rankList[7];  /* 0x8c5489b0: [1..n] block addresses sorted by position */
    int32_t order[6];      /* G+0x1d9e8: car index by rank (written by 0x8c07e900) */
    int32_t carCount;      /* G+0xb4 */
    int32_t gameMode;      /* G+0xb8 (M) */
    int32_t raceType;      /* G+0xd8 (D) */
    int32_t flag2ee0;      /* G+0x2ee0 */
    int32_t flag1defc;     /* G+0x1defc, the demo flag (nonzero: fixed rank ladder) */
    int32_t word186124;    /* 0x8c186124 */
    int32_t focusCar;      /* *(*(u32*)0x8c5215cc + 0x414) */
    int32_t raceTimeMs;    /* 0x8c53bb00 */
    float P[15];           /* 0x8c53bb04, set by 0x8c07f1dc */
    float boost[4];        /* 0x8c114b0c: scale (1.0), rank bias (3.5), gain when behind
                              (0.2), smoothing (0.002) */
    float trackLength;     /* 0x8c548a2c */
    float cap;             /* 0x8c114680 (1.6) */
    int32_t debugFlag;     /* 0x8c0f7694 (0 in the image; debug text is not ported) */
} AiRubberWorld;

void aiRubberDefaults(AiRubberWorld *w);   /* file-image values of boost[], cap */
void aiRubberGlobalBoost(AiRubberWorld *w); /* 0x8c0af0e8 */
void aiRubberUpdate(AiRubberWorld *w);      /* 0x8c07ebec */
#endif
