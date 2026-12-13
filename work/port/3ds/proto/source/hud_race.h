/* hud_race: the race state the original HUD shows, taken from the port's lap ledger. Pure C (host-tested). */
#ifndef MSR_HUD_RACE_H
#define MSR_HUD_RACE_H
#include <stdbool.h>
#include "event.h"
#include "event_kind.h"
#include "eventresult.h"
#include "hud_compose.h"

typedef struct {
    bool wrongWay;      /* car+0x3e4 > 60 */
    bool fieldKnown;    /* the race has no opponents, or all their start line crossings reach hudRaceOpponentLap */
    int32_t recordMs;   /* saved lap record loaded at race start (Time Attack), 0 = none */
    int32_t recordSplits[2]; /* saved Time Attack cumulative splits [0]=split1, [1]=split2 (0 = none) */
    /* the player's style counters, when the race keeps them */
    bool scoring;
    bool hit;           /* a penalised contact in the last 3 s (car+0x3ec set) */
    float styleHeld;    /* car+0x3e8, the slide being counted */
    bool chain;         /* points above the chain's anchor (G+0x374 != G+0x378) */
    /* Race position 0x8c07b30e from the AI driver record (D+0x1f4/0x200/0x224/0x228) and float clock 0x8c545718. */
    const uint8_t *driver0;
    float aiClock;
    /* Live EventResultState for CHALLENGE (mode 6) and bonus clock (G+0xd0); NULL when inactive. */
    const EventResultState *rules;
    int rulesLap, rulesSplit; /* D+0x1ee, D+0x1ec (-1 before start line) */
    /* Odometer (0x8c0ad564): D+0x30 in metres. */
    bool odometerOn;
    float odometerM;
} HudRaceInput;

/* Fills the event part of *st (mode, panels' values, banners). Speed, gear, rpm and units are the caller's.
 * event == NULL (free drive, or no admitted packet) leaves mode = -1. in may be NULL (nothing of it known).
 * Returns true when the original's HUD for this mode is ported, false when the caller must keep its own top HUD. */
bool hudRaceFill(HudState *st, const RaceEvent *event, const EventSetup *setup, const EventKind *kind,
                 const HudRaceInput *in);

/* An opponent crossed the start line (opponent car 1..). started: it had crossed it before, so a lap ends here. */
void hudRaceOpponentLap(int car, bool started, int32_t crossingMs);
/* An opponent crossed any gate (0=start/finish, 1=split1, 2=split2), for One-on-One split delta 0x8c07ab88. */
void hudRaceOpponentGate(int car, int lap, int gate, int32_t crossingMs);
/* 0x8c07b30e: 1-based position from driver record D0 and clock 0x8c545718, or 0 while hidden (< 1 s since change). */
int hudRacePosition(const uint8_t *driver0, float aiClock);
/* 0x8c0c8b80: per-tick odometer increment in metres (adds sqrt(vx^2 + vz^2) when > 0.005 m). */
float hudOdometerStep(float distM, float vx, float vz);
/* Per-race odometer state (car+0x40, car+0x48 = horizontal velocity per tick in metres). */
void hudRaceOdometerReset(float startM);
void hudRaceOdometerTick(const uint8_t *car);
float hudRaceOdometerValue(void);

/* The one-player message area 0x8c07cc88 for one drawn frame of the original. blocked: the countdown or FINISH! has
 * drawn. timer is the Kudos mark's frame count (0x8c53ba80), kept by the caller. Returns HUD_MSG_*. */
int hudMessage(bool blocked, bool hit, float styleHeld, bool wrongWay, bool chain, int *timer);

/* "This Lap", the decision of 0x8c07b93c. split = D+0x1ec (-2, -1 before the start line, else sectors done),
 * lap = D+0x1ee, limit = laps of the race (0x8c1a3f74, 0 = none), the three times from the driver record.
 * Returns milliseconds, HUD_NO_TIME (dashes) or HUD_BLANK (label only). */
long hudThisLap(int split, int lap, int limit, int32_t clock, int32_t lapStart, int32_t crossing, int32_t held);
#endif
