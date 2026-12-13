#ifndef MSR_AI_RACE_H
#define MSR_AI_RACE_H
/* The original opponent AI (ai_brain.c) in a live race. The brain keeps all retail state in its own memory; each
 * tick the live car records (VehicleSim.car, retail layout, 0x508 bytes) are copied in and the AI outputs back.
 * Order per tick (E4, 0x8c03bad4): race clock, brain tick 0x8c0a4f6c; per car: AI output 0x8c0a5538, start hold,
 * physics; race order 0x8c07e900 and rubber band 0x8c07ebec; car contacts; recovery 0x8c0a50d0. So the physics and
 * the tracker use the D+0x44 scale of the previous tick. The AI ticks during the countdown; no call means no tick
 * (pause). There is no intro camera in the port.
 *
 * Pack files, all made from the owner's disc (tools/add_rosters.py, tools/ai_overlay.py); without one of them a
 * race has no opponents:
 *   <pack root>/ai_data.bin     .data tunables (and, when present, the chapter AIPerformanceScale words)
 *   <scene root>/ai_path.bin    the circuit's AI line container
 *   <scene root>/ai_speed.bin   the speed records that follow that container in the area slot
 *
 * One race at a time (static state). Never calls the logger: failures come back as text. */
#include <stdbool.h>
#include <stdint.h>
#include "ai_brain.h"
#include "event.h"
#include "event_session.h"
#include "race_cars.h"

typedef struct {
    const char *packRoot, *sceneRoot;   /* with the trailing slash */
    const EventSetup *setup;            /* race kind, rain, chapter */
    const EventConfig *config;          /* tick rate */
    const float *startDelay;            /* D+0x2c per car slot, NULL = 4.0 s for every car */
    const CollisionGrid *grid;          /* the AI wall ray reads the same edges as the physics */
} AiRaceRequest;

/* After raceCarsInit (records set up, placed and settled), on every start and restart. Runs the retail race start
 * and attaches the brain to rc. A restart in the same scene with the same cars keeps the loaded route, as the
 * original does. Returns NULL, or why the brain cannot drive this race (rc is then left without a brain). */
const char *aiRaceStart(RaceCars *rc, const AiRaceRequest *request);
/* Release the route, walls and brain memory (end of a race session). */
void aiRaceUnload(void);
/* What the last aiRaceStart could not take from the pack or the roster, for the log; "" when nothing. */
const char *aiRaceNotes(void);

/* Tick, called by raceCarsTick when rc->brain is set. */
void aiRaceTickBegin(RaceCars *rc);
void aiRaceCarBegin(RaceCars *rc, int i);    /* before car i's physics */
void aiRaceCarStepped(RaceCars *rc, int i);  /* after it: later cars see this record */
void aiRaceTickOrder(RaceCars *rc);
void aiRaceTickEnd(RaceCars *rc);            /* after the car contacts */
bool aiRaceStarted(const RaceCars *rc);      /* 0x8c53b384: the countdown is over */
bool aiRacePlayerDone(const RaceCars *rc);   /* the player finished or timed out: the AI drives car 0 */
/* The race goes on for 15 s after that; only then are the places taken (0x8c073da2 then 0x8c0c7b30,
 * qa/evidence/E7-a, E7-e). True while that is running: keep ticking and do not take the result yet. */
bool aiRaceHolding(const RaceCars *rc);

/* A car completed the race laps (the finish block of 0x8c07e38c): finishing place = its rank now. For car 0 the
 * AI takes over (0x8c0a5752). */
void aiRaceCarFinished(RaceCars *rc, int i);
/* A car completed a lap of a race without a lap limit (CHALLENGE OVERTAKE and LAP). The same block of 0x8c07e38c
 * sets D+0x224 with place and time, but not D+0x220: no hand-over. The race order sort 0x8c0a336e reads D+0x224. */
void aiRaceCarLapped(RaceCars *rc, int i);
/* The race ended for the player: finished, or the event clock ran out (0x8c07e0a8: hand over, no place). */
void aiRacePlayerEnd(RaceCars *rc, bool finished);

/* Driver records (stride 0x28c, D+0x1f4 = rank) for Kudos, or NULL without a brain. */
const uint8_t *aiRaceDrivers(const RaceCars *rc);
/* Distance driven in race-order terms: lap counter A+0x128 * lap length + progress A+0x38. */
float aiRaceProgress(const RaceCars *rc, int i);
float aiRaceLapLength(const RaceCars *rc);
int aiRaceRank(const RaceCars *rc, int i);   /* 1-based current race position, 0 unknown */
int aiRacePlace(const RaceCars *rc, int i);  /* finishing place by 0x8c0c2640, 0 = no place */
/* "places=.. held_ms=.. pair_contacts=.." for the log, when the result is taken. */
const char *aiRaceSummary(const RaceCars *rc);
/* Replace the gate-time order of an event result with the original's finishing places. */
void aiRaceFillGrid(const RaceCars *rc, EvsGrid *grid);

/* The brain's memory, for tests and diagnostics (NULL without a brain). */
AiBrain *aiRaceBrain(const RaceCars *rc);
#endif
