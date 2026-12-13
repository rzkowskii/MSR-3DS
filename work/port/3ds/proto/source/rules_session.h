#ifndef MSR_RULES_SESSION_H
#define MSR_RULES_SESSION_H
#include <stdbool.h>
#include "eventresult.h"   /* lanes/4.2/source (patch 0001 of lane 4.2) */

/* Multi-circuit event session (TIMED RUN 2..4 circuits, STREET RACE 2..10, ONE ON ONE up to 3).
 * A thin sequencer over the oracle-verified routines of lane 4.2. What the original does between
 * circuits, from the disassembly:
 *   - the advance routine 0x8c01c930..0x8c01c9a2 adds 1 to G+0xc4 (0x8c01c992), re-runs the race
 *     init 0x8c01bbc4 and returns to the pre-race page 0x8c067a2c;
 *   - the race start (0x8c01b68e) calls the clock setup only when G+0xc4 == 0, so the TIMED RUN
 *     clock G+0xcc/G+0xd0 carries over to later circuits unchanged;
 *   - the results function 0x8c0c35dc runs after every circuit; the writers write value4/flag 8
 *     only on the last circuit (circuitIndex+1 == circuits) but always write field2.
 * The dispatch is on the live mode G+0xd8 (0x8c0c35dc), not on the stage record.
 * Per circuit the race load clears every driver record from +0x220 (time-out/finished/place) and the
 * end stamp G+0x1df34 (rsLoadCircuit); the places come from 0x8c0c2640 (rsSnapshotPlaces).
 * See qa/evidence/E7-*.md. Not modelled: the helper 0x8c0c2b82. */

typedef struct {
    EventResultState s;
    EventResultHooks hooks;
    bool circuitRunning;
    bool finished;           /* the last circuit's results were written */
    EvrDriver cars[EVR_SLOTS];
    int32_t byPlace[EVR_SLOTS];   /* 0x8c54fb54: slot in each place of the last snapshot */
} RulesSession;

/* Event begin (G+0xc4 = 0, clock = 0, 0x8c01c234). `s` carries the stage record, record flags and
 * the requested values; the caller fills mode/subtype/carCount/frame rate/etc before this call. */
void rsBegin(RulesSession *r, const EventResultState *initial, const EventResultHooks *hooks);
/* Grid start of the current circuit: evrRaceStart, then the clock enable 0x8c01bd70. */
void rsStartCircuit(RulesSession *r);
/* `ticks` calls of the per-tick clock 0x8c07e0a8. */
void rsTick(RulesSession *r, int ticks);
/* Finishing place (1-based) of `slot` on circuit `circuit` (G+0x25c + 28*circuit + 4*slot). */
void rsSetPlace(RulesSession *r, int circuit, int slot, int place);
/* The writer lists of the results function 0x8c0c35dc (not hired car), for a completed run
 * (s.completed, G+0x1ccc4) or one that was not (qa/EVENT-RULES.md section 2, qa/evidence/E16): record
 * flag 4 for a completed run (always in TIMEATTACK), then standings and the kind's writer. Counter
 * serialisation (0x8c0c3240) is eventKudosScoreKind. CAR CHALLENGE has its own step
 * (evrCarChallengeResults). */
void rsDispatch(RulesSession *r);
/* rsDispatch for the current circuit. Returns true when this was the last circuit. */
bool rsFinishCircuit(RulesSession *r);
/* Round advance test 0x8c0c7cf6..0x8c0c7d64 after rsDispatch: another circuit follows only when the
 * record has flag 4, a TIMED RUN still has time on G+0xcc, and this was not the last circuit. */
bool rsContinues(const RulesSession *r);
/* The advance: G+0xc4 += 1 when another circuit follows. Returns false (nothing done) on the last. */
bool rsAdvance(RulesSession *r);
/* Race load of the current circuit; call after rsStartCircuit. Car 0 is the player. */
void rsLoadCircuit(RulesSession *r);
/* One checkpoint crossing (evrLineCross). Returns its EVR_CROSS_* bits; EVR_CROSS_HANDOVER means the
 * player's race is over (let the computer drive the car, hold, then take the results). */
unsigned rsLineCross(RulesSession *r, int car, float fraction, int sectors, float now);
/* On leaving the end-of-race hold, before rsFinishCircuit: places of this circuit (0x8c0c2640).
 * The caller keeps cars[i].position current until then. */
void rsSnapshotPlaces(RulesSession *r);

#endif
