#ifndef MSR_ROUTE_GUARD_H
#define MSR_ROUTE_GUARD_H
/* Route guard: wrong-way detection, route progress, stuck recovery and the
 * finish/time-out autopilot handover of MSR.BIN (Dreamcast USA Rev A).
 * Clean-room port from SH-4 disassembly; every function below names its
 * retail address. Records are raw byte images (car record 0x508 bytes,
 * AI driver block "A" 0x144 bytes) so the port can be compared byte for byte
 * with the retail code in the SH-4 oracle.
 *
 * Who runs what (MSR.BIN LOOP B, 0x8c03bef0..0x8c03bf62, every car, every tick):
 *   0x8c0a50d0(i)  stuck recovery    (only if word 0x8c548a44 != 0 and car+0x344 != 0)
 *   0x8c052fde / 0x8c053106 kudos contact
 *   0x8c0c8a82(car) lap gate step   (port: event.c eventStep, already matched)
 *   0x8c0c8b80(car) distance odometer
 *   0x8c0531ea(car) kudos slide + WRONG-WAY counter (this file: tail only)
 * HUD: 0x8c079884(i) draws "WRONG WAY" when car+0x3e4 > 60 (2 s at 30 Hz). */
#include <stdint.h>
#include "aidriver_path.h"

#define RG_CAR_SIZE 0x508
#define RG_AI_SIZE 0x144

/* 0x8c0a358c prefix (0x8c0a358c..0x8c0a3600): route progress of an AI block.
 * prev/cur are the signed cross-line distances 0x8c0a39c8 of the block's
 * position against segments A+8 and A+4 (as aiTrackerStep computes them).
 * Writes A+0x1c (fraction*4096, only when prev != cur) and A+0x38
 * (distance along the lap, wrapped by fmod(x + lap, lap)). Every car,
 * the human ones included, has a block: LOOP 0x8c0a4c28 copies car+0x30..0x38
 * into A+0x20..0x28 for all cars and the tracker runs for all of them. */
void rgTrackProgress(const AiPath *path, uint8_t *A, float prev, float cur);

/* 0x8c0531ea 0x8c0531fc..0x8c05328e: cosine between the car's horizontal
 * axis car+0x20 (normalised, Y zeroed, normalised again) and its horizontal
 * velocity car+0x40 (same treatment). Uses the retail helpers 0x8c02bfdc
 * (normalise, 1/len multiply) and 0x8c02bfb6 (FIPR dot). */
float rgHeadingDot(const uint8_t *car);

/* 0x8c0531ea tail 0x8c053428..0x8c053458. progress = A[car+0x414]+0x38.
 * If car+0x3e0 > progress and !(dot > 0): car+0x3e4 += 1, else car+0x3e4 = 0.
 * Then car+0x3e0 = progress. Returns the new counter. */
int32_t rgWrongWayStep(uint8_t *car, float progress, float dot);

/* 0x8c079884: banner shown when car+0x3e4 > 60 (and the HUD gate
 * 0x8c073ea0(0x8c186044) is nonzero, which the caller decides). */
int rgWrongWayShown(const uint8_t *car);

/* ---- stuck recovery 0x8c0a50d0 (AI-only; the human car returns early) ---- */
typedef struct {
    void *ctx;
    void (*tracker)(void *ctx, uint8_t *A);   /* 0x8c0a07e8 */
    /* 0x8c09bdb4(origin, dir, out, len): xz ray through the wall grid. */
    int (*ray)(void *ctx, const float origin[3], const float dir[3], float *out, float len);
    void (*resume)(void *ctx, uint8_t *A);    /* 0x8c0a4596 */
    void (*resetA)(void *ctx, uint8_t *A);    /* 0x8c0a18e8 */
    void (*resetB)(void *ctx, uint8_t *A);    /* 0x8c0a0cda */
} RgStuckHooks;

typedef struct {
    int32_t frameGate;   /* word 0x8c114914 (60 in the image) */
    float minSpeed;      /* 0x8c0f7344 (0.05) */
    float stateParam;    /* 0x8c548a28 (0.1 after init 0x8c0a3d30) */
    float resetParam;    /* 0x8c548a38 (5.0 after init 0x8c0a3c4c) */
} RgStuckParams;

/* 0x8c0a50d0(i). count = &word 0x8c548a4c[i]. */
void rgStuckStep(uint8_t *A, const uint8_t *car, int32_t *count, const RgStuckParams *p,
                 const RgStuckHooks *h);
/* 0x8c0a4fec(A): enter state 2 (reverse out). */
void rgStuckEnterReverse(uint8_t *A, float stateParam);
/* 0x8c0a5010: counters 0x8c548a4c[0..5] that did not move since last tick drop to 0. */
void rgStuckDebounce(int32_t cnt[6], int32_t prev[6]);

/* 0x8c0a5752(i): hand a car to the AI driver (race finished 0x8c07e6d8,
 * time-out 0x8c07e142, race init 0x8c07d9e0). car+0x418 = 0, A+0x120 = 1,
 * tracker(A), A+0xd8 = 0, A+0xdc = 20.0, A+0x118 = (s16) segment(A+4)+0x28. */
void rgHandToAi(const AiPath *path, uint8_t *car, uint8_t *A, const RgStuckHooks *h);

#endif
