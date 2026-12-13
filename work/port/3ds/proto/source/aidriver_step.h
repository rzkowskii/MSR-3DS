#ifndef MSR_AIDRIVER_STEP_H
#define MSR_AIDRIVER_STEP_H
/* AI driver control-output stage: 0x8c0a5538 (write car+0x320..0x332 from the AI block A),
 * with its callees 0x8c0a57b8 (off-line / wrong-way override) and 0x8c09da6c (avoid human cars).
 * All records are kept in their retail byte layout so the port can be compared byte for byte:
 *   car record   0x508 bytes  (retail 0x8c51f79c + i*0x508)
 *   AI block A   0x144 bytes  (retail 0x8c5481fc + i*0x144)
 * The upstream AI "brain" that fills A (0x8c0a4f6c and its tree) is NOT part of this port. */
#include <stdint.h>
#include "aidriver_path.h"

#define AI_CAR_SIZE 0x508
#define AI_BLOCK_SIZE 0x144
#define AI_MAX_CARS 6

typedef struct {               /* .data tunables, file-image defaults in aiDriverDefaultParams */
    float deadBand;            /* 0x8c114948  0.2  counter-steer dead band (radians) */
    float counterGain;         /* 0x8c11494c -5.0  counter-steer gain */
    float gainScale;           /* 0x8c114950  0.0  gain scale when car+0x3dc != 0 */
    float minSpeed;            /* 0x8c114954  0.2  57b8: no override below this speed */
    float minAlong;            /* 0x8c114958  0.1  57b8: no override below this along-line speed */
    float lateralLimit;        /* 0x8c11495c  2.0  57b8: A+0x3c window */
    float edgeMargin;          /* 0x8c114960  2.0  57b8: margin to segment +0x14/+0x18 */
    float pedalMin;            /* 0x8c114964 -0.2  (read by other code; kept for layout) */
    int32_t flags;             /* 0x8c114968  0x15 57b8 behaviour bits */
    float steerSlew;           /* 0x8c0f7340  0.2  max steering change per call */
    int32_t edgeSteerOff;      /* 0x8c0f736c  1    da6c: 0 enables the steer-away-from-edge branch */
} AiDriverParams;

typedef struct {
    uint8_t *cars[AI_MAX_CARS]; /* car records (AI_CAR_SIZE bytes each, e.g. VehicleSim.car), by car index */
    uint8_t *blocks;           /* carCount AI blocks of AI_BLOCK_SIZE bytes */
    int32_t carCount;          /* 0x8c1860f8 */
    const AiPath *path;        /* maps A+0x04 segment addresses */
    uint8_t pad[20];           /* 0x8c114934 virtual-pad byte block (bytes 13..18 used) */
    uint32_t rng;              /* 0x8c11491c */
    int32_t raceTimeMs;        /* 0x8c53bb00 (elapsed race clock in ms: 0x8c07db88, 0x8c07e0a8; qa/evidence/E4-residuals.md) */
    int32_t hornTimer[AI_MAX_CARS];   /* 0x8c548aa4 */
    int32_t nearHuman[AI_MAX_CARS];   /* 0x8c54d4a4 */
    int32_t hornFlag;          /* 0x8c548ae4 */
    int32_t debugOverlay;      /* 0x8c114b08 (-1 = off; the port never prints) */
    AiDriverParams p;
} AiDriverWorld;

void aiDriverDefaultParams(AiDriverParams *p);
/* 0x8c0a5538(car_i, i) */
void aiDriverOutput(AiDriverWorld *w, int32_t i);
/* 0x8c0a57b8(car_i, i) */
void aiDriverLineOverride(AiDriverWorld *w, int32_t i);
/* 0x8c09da6c(A_i, car_i + 0x320): 1 = brake for a human car ahead */
int32_t aiDriverAvoidHumans(AiDriverWorld *w, int32_t i);
#endif
