#ifndef MSR_EVENT_KIND_H
#define MSR_EVENT_KIND_H
/* Per-kind end conditions and result-record fields on top of the lap ledger
 * (event.c). Mirrors the result writers dispatched at 0x8c0c36e0 for the
 * kinds a solo player can complete; see qa/integration/ROUTES-EVENTS-WIRE.md.
 * Kinds that need opponents (ONE ON ONE, STREET RACE, CHALLENGE OVERTAKE/LAP,
 * HEAD TO HEAD, CHAMPIONSHIP) or that the retail game never runs (CHALLENGE
 * CONE, DISTANCE, STOPZONE*, MINSPEED) report their missing input instead of
 * inventing a result. The CHALLENGE types the game runs are judged by their
 * live rules in event_session.c. */
#include <stdbool.h>
#include <stdint.h>
#include "event.h"
#include "eventrules.h"
#include "eventresult.h"

typedef enum {
    EVENT_KIND_SOLO=0,                /* ledger alone decides the outcome */
    EVENT_KIND_NEEDS_OPPONENTS=1,     /* AI cars, places, per-circuit wins */
    EVENT_KIND_NEEDS_COUNTERS=2,      /* CHALLENGE live counters not located */
    EVENT_KIND_UNSCORED=3             /* modes 2/8 (0 Kudos); 4/7 not scored */
} EventKindSupport;

typedef struct {
    EventSetup setup;
    EventPhase lastPhase;
    int32_t raceStartMs;      /* crossing time of the first admitted gate */
    int32_t elapsedMs;        /* active countdown or race elapsed, frozen at results */
    int32_t selectedTargetMs; /* Optional Hotlap request or Timed Run limit. */
    int32_t timeLeftMs;       /* TIMED RUN / timed CHALLENGE: limit - elapsed, >= 0 */
    int32_t valueMs;          /* value the writer stores in record +4, EVENT_NO_TIME if none */
    int32_t routeBest[3];     /* Best complete lap tuple, kept even after its history row rolls out. */
    bool countdownGo;         /* Presentation GO visible after the current step. */
    bool timedOut;            /* the limit expired before the laps were completed */
} EventKind;

EventKindSupport eventKindSupport(const EventSetup *setup);
/* The Hotlap measurement from completed laps, or EVENT_NO_TIME before a lap. */
int32_t eventHotlapTime(const RaceEvent *event, unsigned subtype);
/* Attempt objective with the packet target as fallback. */
int32_t eventKindTargetMs(const EventKind *kind, const EventConfig *config);
/* Later Timed Run circuits take prior series elapsed time. Pass the previous
 * stage's finish on advance, or the clock at restart on the same stage. */
void eventKindRestart(EventKind *kind, const EventSetup *setup, const EventConfig *config,
                      int32_t selectedTargetMs, int32_t seriesElapsedMs);
/* Advance current GO, apply Timed Run expiry, then admit any gate crossing. */
bool eventKindDriveStep(EventKind *kind, RaceEvent *event,
                        const GatePoint *previous, const GatePoint *current);
/* Call after eventKindDriveStep. Applies remaining kind-specific end conditions
 * and returns true on the tick the event entered results. */
bool eventKindStep(EventKind *kind, RaceEvent *event, const EventConfig *config);
/* Freeze a solo course attempt on confirmed Quit. A completed lap can still
 * qualify for a route record after an abandoned Quick Race. */
bool eventKindEndCourseAttempt(EventKind *kind, RaceEvent *event);
const int32_t *eventKindRouteBest(const EventKind *kind);
/* The best lap tuple driven so far, in any mode and phase (Time Attack record of 0x8c0c2d48). */
const int32_t *eventKindLapBest(const EventKind *kind);
/* Fills the fields of the retail result state (G+...) that this ledger holds:
 * mode, circuit, completed, best/average lap, event clock and the requested
 * time. Places, record bytes and the other requests are the caller's. */
void eventKindResultState(const EventKind *kind, const RaceEvent *event, const EventConfig *config,
                          EventResultState *state);
/* Writes the Hotlap result or terminal Timed Run result through rsDispatch. A Timed Run timeout
 * before the final circuit leaves value4 as supplied by the caller. Style and
 * penalties are left untouched. Returns false for successful intermediate
 * stages, unsupported rules or events that have not reached results. */
bool eventKindRecord(const EventKind *kind, const RaceEvent *event, const EventConfig *config,
                     EventRulesRecord *record);
#endif
