#ifndef EVENT_DISTANCE_H
#define EVENT_DISTANCE_H
#include <stdint.h>

/* The distance the CAR CHALLENGE writer adds to the profile (qa/evidence/E21, E26): the driver words
 * D+0x30 (distance driven) and D+0x230 (its value at the last completed lap). */
typedef struct {
    float driven;     /* D+0x30 */
    float lastLap;    /* D+0x230 */
} EvDistance;

/* Race start. The garage CAR CHALLENGE record stages 0.0 in its word +0x24 (0x8c0524f8: fldi0 fr3, stored at
 * 0x8c052544) and the circuit start copies it to D+0x30 (0x8c01c480, 0x8c0121a4); D+0x230 starts at 0. */
void evdStart(EvDistance *d);
/* Race start with a given D+0x30 (E30): a garage car's Time Attack or race starts at the garage record's +0x24
 * (0x8c01c272, see evrMileageStart in eventresult.h); D+0x230 starts at 0. */
void evdStartAt(EvDistance *d, float start);
/* 0x8c0c8b80, once per car update: unless car word +0x418 is 2, add sqrt(vx*vx+vz*vz) (car +0x40, +0x48)
 * to D+0x30 when it exceeds 0.005 (float 0x3ba3d70a at 0x8c0c8bcc). car is the native record (0x508 bytes). */
void evdTick(EvDistance *d, const uint8_t *car);
/* 0x8c07e612..0x8c07e624, a completed lap in the checkpoint crossing 0x8c07e38c: D+0x230 = D+0x30. */
void evdLap(EvDistance *d);

#endif
