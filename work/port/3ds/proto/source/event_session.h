#ifndef MSR_EVENT_SESSION_H
#define MSR_EVENT_SESSION_H
/* One Chapter event across all its circuits, on the retail result writers
 * (rules_session.c / eventresult.c). The live race supplies the lap ledger
 * (event_kind.c), the other cars' gate crossings and the Kudos counters; this
 * module holds what the original keeps in G between circuits: the circuit
 * index, the place table and the live record.
 *
 * Used for HOTLAP and TIMED RUN (quit only: their finished results are the
 * event_kind.c / event_kudos.c path), ONE ON ONE, STREET RACE and the five
 * CHALLENGE types the game runs (live rules: challenge_rules.c).
 * Evidence: qa/evidence/E7-*.md, E15, E15b, E16-event-flow.md, E19-overtake-lap.md. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "event_kind.h"
#include "event_kudos.h"
#include "kudos_asset.h"
#include "challenge_rules.h"
#include "kudos.h"
#include "rules_session.h"

#define EVS_CARS EVR_SLOTS

/* The cars at the moment the results are taken. Slot 0 is the player. */
typedef struct {
    int cars;                 /* player + opponents the race requires */
    bool known;               /* every required car is live and its gates are tracked */
    bool finished[EVS_CARS];  /* did the lap count */
    int32_t finishMs[EVS_CARS];
    unsigned gates[EVS_CARS]; /* checkpoint crossings so far */
} EvsGrid;

/* The original AI's progress record of each car (0x8c5481fc + 0x144 * car),
 * which CHALLENGE OVERTAKE and LAP read: route distance within a lap (+0x38),
 * lap byte (+0x128) and the track length 0x8c548a2c. */
typedef struct {
    int cars;                 /* 0 when the AI does not run */
    float trackLength;
    const uint8_t *record[CHALLENGE_CARS];
} EvsProgress;

typedef struct {
    bool active;
    bool quickGrid;           /* unscored Quick Race, per-car release delays only */
    RulesSession rules;
    int32_t raceIndex;
    int32_t request;          /* handicap s / finishing place / points / speed, per mode */
    /* CHALLENGE live rules. */
    ChallengeState challenge;
    ChallengeTickInput tickInput;
    bool blind;               /* a racing tick lacked the car velocity or the progress records: no result */
    float hostGain;           /* host harness only (MSR_HOST_GAIN) */
    /* The progress records as the last update left them: the original's clock tick (0x8c07e0a8) runs
     * before that update's brain tick (0x8c03bad4), so it judges these, not the newest ones. */
    bool held;
    float heldDistance[CHALLENGE_CARS];
    int8_t heldLap[CHALLENGE_CARS];
    /* Score inputs; opponent scales come from the event's .kudos file. */
    bool scoreInputs;
    EventRulesContext context;
    /* Outcome of the last evsFinishCircuit. */
    bool joker;               /* 0x8c01b864: bit 0x10 stays set across circuit 0 start/restart */
    bool resultReady;         /* record below is the retail record to store */
    bool placesUnknown;       /* an opponent result could not be established */
    bool quit;
    EventRulesRecord record;
    int place, points;        /* player's place on this circuit, points so far */
} EventSession;

/* True for the Chapter kinds this module holds. */
bool evsHandles(const EventSetup *setup);
/* True when the retail writers here produce the finished result: ONE ON ONE,
 * STREET RACE and CHALLENGE. */
bool evsOwnsResult(const EventSession *session);
/* The value of this attempt (pre-race page 0x8c06581c). handicap is the menu's
 * ONE ON ONE choice, chosen its STREET RACE or CHALLENGE choice (0 = take the
 * original's default); saved is the profile record of the race. */
int32_t evsRequest(const EventSetup *setup, int32_t handicap, int32_t chosen, bool mph,
                   uint8_t savedFlags, int16_t savedField2);
/* Race objective line for ONE ON ONE, STREET RACE and CHALLENGE. */
void evsObjective(const EventSetup *setup, int32_t request, bool mph, char *text, size_t capacity);
/* G+0x3308, after evsBegin. */
void evsSetUnits(EventSession *session, bool mph);
/* 0x8c01b864: mark this event attempt as played with a Joker (sets bit 0x10). */
void evsSetJoker(EventSession *session, bool joker);
/* CHALLENGE score inputs from the race's .kudos file (NULL when absent). */
void evsChallengeScoreInputs(EventSession *session, const EventSetup *setup, const KudosContext *context);
/* Why a race whose pass could not be scored (and so not saved) must not start.
 * soloReady: the HOTLAP / TIMED RUN score inputs are loaded. */
const char *evsScoreBlocker(const EventSession *session, const EventSetup *setup, bool soloReady);
/* One simulation tick of a CHALLENGE, after eventKindDriveStep: the clock and
 * the live rules (0x8c07e0a8 with 0x8c052bac), then a gate crossing and its
 * speed sample (0x8c07e38c, 0x8c05394e). car is the native car record, NULL
 * when the native simulation did not step; progress is read by OVERTAKE and LAP
 * only (NULL otherwise). */
void evsDriveTick(EventSession *session, const RaceEvent *event, bool crossed,
                  const uint8_t *car, int16_t penaltyB, const EvsProgress *progress);
/* Achieved value of a finished CHALLENGE: speed in the shown unit, passes
 * (OVERTAKE) or the lapping time in ms, 0 when not lapped (LAP). */
int32_t evsChallengeValue(const EventSession *session);
/* The live line of the original's challenge panel 0x8c05346e for OVERTAKE ("Overtaken", passes / asked, G+0x1e0c4
 * and 0x8c113b7c) and LAP ("Car has been lapped" once G+0x1e0c4 is not 0). False when nothing is shown. */
bool evsChallengeLive(const EventSession *session, char *text, size_t capacity);
/* The same panel as numbers, for a HUD that draws it itself (0x8c05346e; qa/evidence/E27). The original draws only
 * "label, then current / target", so current and target are its two words; remaining is derived (not drawn). */
typedef enum { EVS_COUNTER_NONE = 0, EVS_COUNTER_OVERTAKE = 1, EVS_COUNTER_LAPPED = 2 } EvsCounterKind;
typedef struct {
    EvsCounterKind kind;
    bool visible;          /* what 0x8c05346e draws now: false once the fail flag (0x8c18621c = G+0x1d8) is set, and for LAP until lapped */
    const char *label;     /* "Overtaken" or "Car has been lapped" */
    int32_t current;       /* G+0x1e0c4 (0x8c1a4108): passes made (OVERTAKE); LAP: non-zero once lapped (the lapping time, ms) */
    int32_t target;        /* 0x8c113b7c: passes asked (OVERTAKE); LAP: the time limit in ms, not drawn */
    int32_t remaining;     /* OVERTAKE: max(target - current, 0), derived; LAP: -1 (undefined) */
} EvsChallengeCounter;
/* False (and *out zeroed) when the event is not an active CHALLENGE of subtype OVERTAKE or LAP. */
bool evsChallengeCounter(const EventSession *session, EvsChallengeCounter *out);
/* ONE ON ONE / STREET RACE score inputs of the loaded circuit: car scales from
 * `cars` (frontend pack, kudos_inputs.h), else from its .kudos file, plus the
 * static race fields (call once per circuit). They hold only if every circuit of
 * the event supplies the same car data. */
bool evsLoadScoreInputs(EventSession *session, const EventSetup *setup, const uint8_t *circuitLaps,
                        const KudosCars *cars, const char *path, uint32_t eventHash, uint32_t meshHash);
/* Event start (circuit 0). saved* are the profile record. */
void evsBegin(EventSession *session, const EventSetup *setup, int32_t request,
              uint8_t savedFlags, int16_t savedField2, int32_t savedValue4);
/* Grid of a circuit (also on a restart): record flags, start release delays and,
 * for ONE ON ONE / STREET RACE, the player's countdown in config->countdownMs. */
void evsStartCircuit(EventSession *session, const EventSetup *setup, EventConfig *config);
/* Quick Race has neither a chapter nor a result record. Use the grid plan's clamped delays. */
void evsQuickGrid(EventSession *session, EventConfig *config, float playerDelay, float opponentDelay);
/* 0x8c03cd06 with the car's own delay D+0x2c, one frame ahead like the player's
 * own release in eventStepGates: false while the car is held. */
bool evsCarReleased(const EventSession *session, const RaceEvent *event, int slot);
/* Round end: places (0x8c0c2640), the writers and the next-circuit test. A run
 * that has not completed its laps is a retail quit. Returns true when another
 * circuit follows. Nothing is written when placesUnknown ends up set. */
bool evsFinishCircuit(EventSession *session, const EventKind *kind, const RaceEvent *event,
                      const EventConfig *config, const EvsGrid *grid);
/* Kudos of the written record with the live counters. False when a passed
 * record cannot be scored. */
bool evsScore(const EventSession *session, const EventKudos *kudos, EventRulesRecord *record,
              EventRulesScore *score);
#endif
