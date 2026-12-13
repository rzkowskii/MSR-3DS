#ifndef MSR_EVENT_KUDOS_H
#define MSR_EVENT_KUDOS_H
#include "event.h"
#include "eventrules.h"
#include "kudos_clock.h"
#include "kudos_contact.h"
#include "kudos_motion.h"
#include "kudos_record.h"

typedef struct {
    KudosClock clock;
    KudosContact contact;
    KudosStyle style;
    KudosRecord record;
    KudosScore score;
    bool inputsKnown,finalized,scored,paused;
} EventKudos;

/* Host harness only (getenv is NULL on the console): MSR_HOST_COUNTERS
 * "style,chains,penaltyA,penaltyB" replaces the live counters when a result is
 * scored, so high-scoring and penalised totals can be driven. */
void eventKudosHostCounters(EventKudos *state);
/* Host harness only (MSR_HOST_WEAVE, getenv is NULL on the console): returns the steering with the test wave
 * added; the identity when the variable is absent. */
float eventKudosHostSteer(float steer);
bool eventKudosHostHandbrake(void);   /* the same variable: handbrake held at the wave peaks */
/* Keeps the application clock across race retries, as native initialization
 * and race restart are separate. Zero-initialize before the first reset. */
void eventKudosRestart(EventKudos *state);
/* The next circuit of a series: the counter block (points, chains, chain anchor, penalty A and B,
 * G+0x374) carries over, the circuit advance 0x8c01c930 does not zero it (qa/evidence/E15 section 3).
 * Call after eventKudosRestart with the state at the end of the circuit before. */
void eventKudosNextCircuit(EventKudos *state,const EventKudos *previous);
/* Call before eventStep; contact eligibility uses the previous crossing state.
 * Unmapped collision categories invalidate successful awards for this attempt. */
void eventKudosBefore(EventKudos *state,const RaceEvent *event,bool paused,
                       bool sceneRunning,bool contactKnown,uint16_t flags,
                       int16_t classification,int32_t progress);
/* Call after eventStep. resultMs is the Hotlap objective time selected by the event kind.
 * Returns true only on the transition to frozen results.
 * Null context (or unscorable inputs) records completion and best time without a score. */
bool eventKudosAfter(EventKudos *state,const RaceEvent *event,const KudosContext *context,
                      int32_t resultMs,KudosVector basis,KudosVector velocity,bool sceneRunning);
/* The Chapter attempt compares against the selected target. The context still
 * binds and scores against the nominal packet thresholds. */
bool eventKudosAfterHotlap(EventKudos *state,const RaceEvent *event,const KudosContext *context,
                           int32_t resultMs,int32_t requestedTargetMs,KudosVector basis,
                           KudosVector velocity,bool sceneRunning);
/* For a Timed Run, supply the live end-condition record from EventKind. */
bool eventKudosAfterTimedRun(EventKudos *state,const RaceEvent *event,const KudosContext *context,
                             const EventRulesRecord *timed,const uint8_t *laps,unsigned circuitCount,
                             KudosVector basis,KudosVector velocity,
                             bool sceneRunning);
/* Scoring for any event kind (0x8c0c3240 then 0x8c05c13c). The caller has
 * already filled record->field2/value4 with that kind's result writer
 * (eventresult.h) and the context from the event's static data. record->flags
 * must be the whole flags byte: the writers do not set flag 4 (completed), the
 * dispatcher 0x8c0c35dc does (0x8c0c36ee..f8), and flags 1|2 and Joker 0x10
 * come from the race start. The four live counters are serialized only into a
 * record with flags 4 and 8. Retail also requires the completed branch itself
 * (G+0x1ccc4), which this function cannot see.
 * Returns false, leaving *record and *score unchanged, for a met target whose
 * counters are not trustworthy or for inputs eventRulesScore rejects. Does not
 * modify the state. */
bool eventKudosScoreKind(const EventKudos *state,const EventRulesContext *context,
                         EventRulesRecord *record,EventRulesScore *score);
#endif
