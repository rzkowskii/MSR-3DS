#ifndef MSR_RACE_START_H
#define MSR_RACE_START_H
/* Native race start / finish timing (MSR.BIN USA Rev A). Clean-room model of:
 *   TIMER init 0x8c098268 / update 0x8c098278 (seconds = frames / tick rate, kudos_clock.c)
 *   ENTRY_EXIT init 0x8c073bb0 (intro flag 0x8c53b388 = 1, go flag 0x8c53b384 = 0)
 *   PRESENTATION init 0x8c073f68 (flyby or immediate start; stamp 0x8c53b38c)
 *   flyby end in 0x8c074246 (0x8c0743da..0x8c074438: intro flag 0, stamp = now)
 *   PRESENTATION update 0x8c074204 (go when now > stamp + 4.0)
 *   CARS start hold 0x8c03cd06 (held while !go || stamp + delay > now)
 *   countdown HUD 0x8c07afb6 (digits 3/2/1/GO, sounds 0x01001111..0x01001414, state 0x8c1145d0)
 *   ENTRY_EXIT update finish exit 0x8c073da2..0x8c073dc8 (now - finish > 2 and not 15 > now - finish)
 * Every float operation keeps the native order so that results are bit-identical (IEEE single,
 * no contraction; build with -ffp-contract=off). */
#include <stdbool.h>
#include <stdint.h>

#define RACE_START_GO_SECONDS 4.0f        /* literal 0x8c0742fc */
#define RACE_START_DEFAULT_DELAY 4.0f     /* D+0x2c: 0x8c01b68e (players), 0x8c0123fc (AI) */
#define RACE_START_FLYBY_PARK 10000.0f    /* stamp while the flyby runs (0x8c073f68) */
#define RACE_START_SOUND_3  0x01001111u   /* 0x8c07b134 */
#define RACE_START_SOUND_2  0x01001212u   /* 0x8c07b13c */
#define RACE_START_SOUND_1  0x01001313u   /* 0x8c07b140 */
#define RACE_START_SOUND_GO 0x01001414u   /* 0x8c07b144 */

typedef struct {
    float seconds, frames;   /* 0x8c545718, 0x8c54571c */
    float stamp;             /* 0x8c53b38c */
    uint32_t intro;          /* 0x8c53b388: nonzero while the pre-race flyby runs (race tick skipped) */
    uint32_t go;             /* 0x8c53b384 */
    int32_t hudState;        /* 0x8c1145d0, static initial value 3 */
} RaceStart;

typedef struct {
    int digit;        /* -1: nothing drawn; 0: GO; n: number n (0x8c07ae28 r5) */
    float param;      /* 0x8c07ae28 fr4 (fraction of the current digit's second) */
    uint32_t sound;   /* 0 or the sound id passed to 0x8c07ada0 */
    bool drawn;       /* 0x8c53ba68 set */
} RaceStartHud;

/* Mode start: TIMER init zeroes the clock; ENTRY_EXIT init; PRESENTATION init.
 * flyby: true when 0x8c073f68 takes the flyby branch (one human, 0x8c189374 == 0, kind not 0/2/0x10). */
void raceStartReset(RaceStart *s, bool flyby);
/* Flyby finished or skipped (0x8c074246 tail). */
void raceStartFlybyEnd(RaceStart *s);
/* TIMER update 0x8c098278; returns false on an invalid refresh (state unchanged). */
bool raceStartTimer(RaceStart *s, float refresh, bool paused);
/* PRESENTATION update 0x8c074204. Returns true on the frame the go flag is raised
 * (the original also re-registers the collision bodies there, 0x8c09d7e0). */
bool raceStartPresentation(RaceStart *s);
/* CARS start hold 0x8c03cd06 predicate: true = car held this tick (velocity/gear zeroed). */
bool raceStartHeld(const RaceStart *s, float delay);
/* Countdown HUD 0x8c07afb6 for player index `player` (sound only for player 0). Updates hudState.
 * blocked: 0x8c53ba68 already set this frame, or 0x8c1a3f40 nonzero (both skip everything). */
RaceStartHud raceStartHud(RaceStart *s, int player, float delay, bool blocked);
/* Finish exit test 0x8c073da2..0x8c073dc8: finishStamp is 0x8c1a3f78 (0 = not finished). */
bool raceStartExitDue(float now, float finishStamp);
/* First frame index (TIMER updates counted from 1 after raceStartReset with flyby=false) on which
 * the go flag is raised and the cars are released, at a given refresh. 0 on invalid input. */
unsigned raceStartGoFrame(float refresh);

#endif
