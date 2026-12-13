#ifndef MSR_CHALLENGE_RULES_H
#define MSR_CHALLENGE_RULES_H
#include <stdbool.h>
#include <stdint.h>
#include "eventresult.h"

/* Live rules of CHALLENGE (mode 6) in MSR.BIN (USA Rev A): the per-tick routine
 * 0x8c052bac, the split-speed sample 0x8c05394e, the stop-zone tracker
 * 0x8c050d18/0x8c050d5e, its lap test 0x8c053a28 and the reset 0x8c052b48.
 * See qa/evidence/E15b-challenge-tick.md; tools/check_challenge_rules.py.
 *
 * Shared words stay in EventResultState: failFlag (G+0x1d8), timedOut
 * (G+0x1ccc0 = player D+0x220), completed (G+0x1ccc4 = player D+0x224),
 * topSpeed (G+0x1e078), speedSum (G+0x1e084), challengeCount (G+0x1e0c4),
 * splitCount (lap limit G+0x1df30), timeoutStamp (end stamp G+0x1df34).
 *
 * The fail flag does not end the race. Only the event clock or the lap limit
 * does; the fail flag decides what the result writer records.
 *
 * "Velocity" below is the car's displacement per update, car+0x40 (x) and
 * car+0x48 (z); "position" is car+0x30 (x) and car+0x38 (z). */

#define CHALLENGE_CARS 6

typedef struct {
    float gap[CHALLENGE_CARS];       /* G+0x1e094 (LAP: [0],[1] are the two progress values) */
    float prevGap[CHALLENGE_CARS];   /* G+0x1e0ac */
    int32_t zoneCount;               /* 0x8c536820 */
    int32_t zonesDone;               /* 0x8c536828: every zone stopped in, in order */
    int32_t zoneNext;                /* 0x8c53682c */
} ChallengeState;

typedef struct {
    int32_t halted;                  /* 0x8c53b380: nonzero skips the whole tick */
    float velX, velZ;                /* player car */
    float trackLength;               /* 0x8c548a2c */
    float routeDistance[CHALLENGE_CARS]; /* progress record 0x8c5481fc + 0x144*slot, +0x38 */
    int8_t lap[CHALLENGE_CARS];      /* progress record +0x128 */
    int32_t playerFirstCrossMs;      /* player D+0x4c */
    int32_t failDamage;              /* G+0x1df28: stage +9 FailDamage, read as a signed byte; 0 = off */
    int16_t penaltyB;                /* G+0x37a: the player's Kudos contact penalty B */
} ChallengeTickInput;

/* One zone, in visit order. Built by 0x8c050a60 from "StopZone<n>" route
 * objects. The shipped disc holds none. */
typedef struct {
    float ax, az, bx, bz;            /* zone record +0/+8 and +12/+20: centre line */
    float halfWidth;                 /* zone record +28 */
} ChallengeStopZone;

/* 0x8c052b48, event start and Restart Race (not between circuits). Also clears
 * the clock bonus. The fail flag is cleared by the same event start. */
void challengeReset(EventResultState *s, ChallengeState *c);
/* Speed in km/h as the rules read it; rate is s->frameRate (30 in a race). */
float challengeSpeedKmh(float velX, float velZ, float rate);
/* 0x8c052bac. Call once per tick after the clock tick, only when not paused
 * (EventResultHooks.challengeTick is that place). */
void challengeTick(EventResultState *s, ChallengeState *c, const ChallengeTickInput *in);
/* 0x8c05394e: call after every checkpoint crossing that was not
 * EVR_CROSS_IGNORED, for the car that crossed, with that car's lap and sector
 * after the crossing. */
void challengeCrossSample(EventResultState *s, float velX, float velZ, int16_t lap, int16_t sector);
/* 0x8c050d5e: car inside the zone and (nearly) at rest. */
bool challengeStopZoneHit(const ChallengeStopZone *z, float posX, float posZ, float velX, float velZ);
/* 0x8c050d18, every tick, player car. `zones` holds c->zoneCount entries. */
void challengeStopZoneTick(ChallengeState *c, const ChallengeStopZone *zones,
                           float posX, float posZ, float velX, float velZ);
/* 0x8c053a28: call on every completed lap (any car), before the
 * challengeCrossSample of that crossing. STOPZONE and STOPZONE_CONES only. */
void challengeLapEnd(EventResultState *s, ChallengeState *c);
/* NULL for the Types the retail game can run. For the others, the reason the
 * port keeps them closed. */
const char *challengeBlocker(int32_t type);

#endif
