#include "event_kind.h"
#include "race_clock.h"
#include "rules_session.h"
#include <stdlib.h>
#include <string.h>

/* Host harness only (getenv is NULL on the console): MSR_HOST_VALUE is the
 * measured value of the run in ms, for runs the autopilot cannot win: the
 * HOTLAP lap or average, the CAR CHALLENGE lap, and the time held on the event
 * clock of a TIMED RUN or split-speed CHALLENGE. */
static int32_t hostValue(void)
{
    const char *text=getenv("MSR_HOST_VALUE");
    return text ? (int32_t)atol(text) : 0;
}

static bool soloStreetRace(const EventSetup *s)
{
    return s->mode==EVENT_STREET_RACE && s->raceIndex<0 && s->chapter<0 &&
           s->circuitCount==1 && !s->opponentCount;
}

static bool courseRecordMode(const EventSetup *s)
{
    return s->mode==EVENT_TIME_ATTACK || soloStreetRace(s);
}

EventKindSupport eventKindSupport(const EventSetup *s)
{
    switch (s->mode) {
    case EVENT_HOTLAP: return s->subtype<=5 ? EVENT_KIND_SOLO : EVENT_KIND_NEEDS_COUNTERS;
    case EVENT_TIMED_RUN: return EVENT_KIND_SOLO;
    case EVENT_CHALLENGE:
        if (s->subtype>=CHALLENGE_TOPSPEED && s->subtype<=CHALLENGE_AVERAGESPLITSPEED) return EVENT_KIND_SOLO;
        return s->subtype==CHALLENGE_OVERTAKE || s->subtype==CHALLENGE_LAP
            ? EVENT_KIND_NEEDS_OPPONENTS : EVENT_KIND_NEEDS_COUNTERS;
    case EVENT_TIME_ATTACK: case EVENT_CAR_CHALLENGE: return EVENT_KIND_UNSCORED;
    case EVENT_STREET_RACE: return soloStreetRace(s) ? EVENT_KIND_UNSCORED : EVENT_KIND_NEEDS_OPPONENTS;
    default: return EVENT_KIND_NEEDS_OPPONENTS;
    }
}

int32_t eventKindTargetMs(const EventKind *kind, const EventConfig *config)
{
    return kind->selectedTargetMs>0 ? kind->selectedTargetMs : (int32_t)config->targetMs;
}

/* Event clock G+0xd4 (qa/evidence/E7-c): TIMED RUN and CHALLENGE Types 1,3,4,5,8
 * count down from GO (race init 0x8c01bd70); Types 6,7,9,10 from the first line
 * crossing; NONE and DISTANCE never. */
static bool limited(const EventKind *k)
{
    if (k->setup.mode==EVENT_TIMED_RUN) return true;
    if (k->setup.mode!=EVENT_CHALLENGE) return false;
    return k->setup.subtype>=CHALLENGE_CONE && k->setup.subtype<=CHALLENGE_LAP &&
           k->setup.subtype!=CHALLENGE_DISTANCE;
}

static bool clockFromGo(const EventKind *k)
{
    if (k->setup.mode==EVENT_TIMED_RUN) return true;
    switch (k->setup.subtype) {
    case CHALLENGE_CONE: case CHALLENGE_STOPZONE: case CHALLENGE_STOPZONE_CONES:
    case CHALLENGE_TOPSPEED: case CHALLENGE_MINSPEED: return true;
    default: return false;
    }
}

void eventKindRestart(EventKind *kind, const EventSetup *setup, const EventConfig *config,
                      int32_t selectedTargetMs, int32_t seriesElapsedMs)
{
    memset(kind,0,sizeof *kind);
    kind->setup=*setup;
    kind->lastPhase=EVENT_COUNTDOWN;
    kind->valueMs=EVENT_NO_TIME;
    /* CHALLENGE LAP: the event clock is the requested time (0x8c01be14). */
    if (setup->mode==EVENT_HOTLAP || setup->mode==EVENT_TIMED_RUN ||
        (setup->mode==EVENT_CHALLENGE && setup->subtype==CHALLENGE_LAP))
        kind->selectedTargetMs=selectedTargetMs;
    if (limited(kind)) {
        kind->elapsedMs=setup->mode==EVENT_TIMED_RUN && setup->circuitIndex ? seriesElapsedMs : 0;
        int32_t left=eventKindTargetMs(kind,config)-kind->elapsedMs;
        kind->timeLeftMs=left>0 ? left : 0;
    }
}

int32_t eventHotlapTime(const RaceEvent *e, unsigned subtype)
{
    if (!e->completed || e->completed>EVENT_MAX_LAPS) return EVENT_NO_TIME;
    if (subtype==HOTLAP_AVERAGE) {
        /* +0x250 is total time since the first crossing divided by completed laps. */
        int64_t sum=0;
        for (unsigned i=0;i<e->completed;i++) sum+=e->times[i][0];
        return (int32_t)(sum/(int64_t)e->completed);
    }
    return e->bestMs;  /* FASTEST/TOP2/TOP3/TOP5 read +0x244 = best lap: INFERRED for TOPn (queue E7) */
}

static int32_t value(const EventKind *k, const RaceEvent *e)
{
    if (k->setup.mode==EVENT_TIMED_RUN) return k->timedOut ? 0 : k->timeLeftMs;
    if (k->setup.mode==EVENT_HOTLAP)
        return hostValue() && e->completed ? hostValue() : eventHotlapTime(e,k->setup.subtype);
    return e->completed ? e->bestMs : EVENT_NO_TIME;
}

/* 0x8c07e0a8: whole ticks once GO is up, before the crossing pass. */
static void advanceClock(EventKind *k, RaceEvent *e)
{
    if (e->phase==EVENT_RESULTS) return;
    const EventConfig *c=&e->config;
    int32_t limit=eventKindTargetMs(k,c);
    if (limit<=0 || (!clockFromGo(k) && e->phase!=EVENT_RACING)) return;
    if (e->start.go || !c->countdownMs)
        k->elapsedMs+=raceClockStep(c->refresh,(int)c->blanks);
    /* The CHALLENGE types without a lap limit end by this clock: never hold it. */
    if (hostValue() && !(k->setup.mode==EVENT_CHALLENGE && (k->setup.subtype==CHALLENGE_TOPSPEED ||
        k->setup.subtype==CHALLENGE_OVERTAKE || k->setup.subtype==CHALLENGE_LAP)))
        k->elapsedMs=limit-hostValue();
    int32_t left=limit-k->elapsedMs;
    k->timeLeftMs=left>0 ? left : 0;
    if (left<=0) { k->timedOut=true; e->phase=EVENT_RESULTS; }
}

bool eventKindDriveStep(EventKind *kind, RaceEvent *event,
                        const GatePoint *previous, const GatePoint *current)
{
    eventAdvanceStart(event);
    /* Presentation raises GO before the retail clock debit and gate pass. */
    if (limited(kind)) advanceClock(kind,event);
    int32_t bestBefore=event->bestMs;
    unsigned lapsBefore=event->completed;
    bool crossed=eventStepGates(event,previous,current);
    /* 0x8c07de7c keeps the best lap and splits of every mode (0x8c1a2d40). */
    if (event->bestMs<bestBefore) {
        unsigned row=eventCompletedLapRows(event)-1;
        memcpy(kind->routeBest,event->times[row],sizeof kind->routeBest);
    }
    /* CAR CHALLENGE ends on the first lap at or under the target (0x8c07e67a).
     * The target is Time: retail never stores a record+4 for mode 8 (E10). */
    if (kind->setup.mode==EVENT_CAR_CHALLENGE && event->completed!=lapsBefore && hostValue()) {
        event->lastMs=hostValue();
        if (event->lastMs<event->bestMs) event->bestMs=event->lastMs;
    }
    if (kind->setup.mode==EVENT_CAR_CHALLENGE && event->completed!=lapsBefore &&
        event->lastMs<=(int32_t)event->config.targetMs) event->phase=EVENT_RESULTS;
    return crossed;
}

bool eventKindStep(EventKind *k, RaceEvent *e, const EventConfig *c)
{
    (void)c;
    if (k->lastPhase==EVENT_RESULTS) return false;
    if (k->lastPhase!=EVENT_RACING && e->phase>=EVENT_RACING) k->raceStartMs=e->crossings ? e->crossingMs : e->clock;
    if (limited(k)) k->countdownGo=e->start.go!=0;
    else if (e->phase==EVENT_RACING) k->elapsedMs=e->clock-k->raceStartMs;
    /* No recomputation at the finish: the original writer 0x8c0c3006 reads the
     * tick-quantised clock G+0xcc+G+0xd0 (0x8c07e0a8 subtracts the frame ms),
     * not the exact lap totals (lane 4.2). */
    bool entered=e->phase==EVENT_RESULTS;
    if (entered) k->valueMs=value(k,e);
    k->lastPhase=e->phase;
    return entered;
}

bool eventKindEndCourseAttempt(EventKind *kind, RaceEvent *event)
{
    if (!courseRecordMode(&kind->setup) || event->phase==EVENT_RESULTS) return false;
    event->phase=EVENT_RESULTS;
    return eventKindStep(kind,event,&event->config);
}

const int32_t *eventKindLapBest(const EventKind *kind)
{
    return kind->routeBest[0]>0 ? kind->routeBest : NULL;
}

const int32_t *eventKindRouteBest(const EventKind *kind)
{
    return kind->lastPhase==EVENT_RESULTS && kind->routeBest[0]>0 ? kind->routeBest : NULL;
}

void eventKindResultState(const EventKind *k, const RaceEvent *e, const EventConfig *c,
                          EventResultState *s)
{
    int32_t target=eventKindTargetMs(k,c);
    s->mode=k->setup.mode;
    s->subtype=k->setup.subtype;
    s->stage.mode=k->setup.mode;
    s->stage.subtype=k->setup.subtype;
    s->stage.circuits=k->setup.circuitCount;
    s->circuitIndex=k->setup.circuitIndex;
    s->completed=c->laps ? e->completed==c->laps : e->completed>0;   /* D+0x224 */
    s->lapBest=e->bestMs;
    /* D+0x250 is 0 until the first lap is complete. */
    s->lapAverage=e->completed ? eventHotlapTime(e,HOTLAP_AVERAGE) : 0;
    s->clockLeft=k->timedOut ? 0 : k->timeLeftMs;
    s->clockBonus=0;
    s->reqHotlap=s->reqTimeLimit=target;
    if (k->setup.mode==EVENT_HOTLAP && hostValue() && e->completed) s->lapBest=s->lapAverage=hostValue();
}

bool eventKindRecord(const EventKind *k, const RaceEvent *e, const EventConfig *c, EventRulesRecord *r)
{
    if (k->lastPhase!=EVENT_RESULTS) return false;
    if (k->setup.mode==EVENT_TIMED_RUN) {
        if (k->setup.circuitIndex>=k->setup.circuitCount ||
            (!k->timedOut && k->setup.circuitIndex+1!=k->setup.circuitCount)) return false;
    } else if (k->setup.mode!=EVENT_HOTLAP || eventKindSupport(&k->setup)!=EVENT_KIND_SOLO) return false;
    RulesSession session={0};
    eventKindResultState(k,e,c,&session.s);
    session.s.record=(EvrRecord){.flags=(uint8_t)((r->flags&~(4|EVENT_RULES_TARGET_MET))|2),
                                 .field2=r->field2,.value4=r->value4};
    rsDispatch(&session);
    r->flags=session.s.record.flags;
    r->field2=session.s.record.field2;
    r->value4=session.s.record.value4;
    return true;
}
