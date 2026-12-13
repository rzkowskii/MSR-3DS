#include "rules_session.h"

enum { M_HOTLAP=0, M_TIMED_RUN=1, M_TIME_ATTACK=2, M_ONE_ON_ONE=3, M_STREET_RACE=5, M_CHALLENGE=6 };

void rsBegin(RulesSession *r, const EventResultState *initial, const EventResultHooks *hooks)
{
    r->s=*initial;
    if (hooks) r->hooks=*hooks; else r->hooks=(EventResultHooks){0};
    r->s.circuitIndex=0;
    r->s.clockLeft=0;
    r->s.clockBonus=0;
    r->circuitRunning=false;
    r->finished=false;
    for (int i=0;i<EVR_SLOTS;i++) { evrDriverReset(&r->cars[i],i==0); r->byPlace[i]=0; }
}

/* D0 words and the EventResultState fields are one memory in the original. */
static void mirrorPlayer(RulesSession *r)
{
    const EvrDriver *d=&r->cars[0];
    r->s.timedOut=d->ended;
    r->s.completed=d->finished;
    r->s.singlePlace=d->place;
    r->s.lapBest=d->bestLapMs;
    r->s.lapAverage=d->averageMs;
}

void rsLoadCircuit(RulesSession *r)
{
    for (int i=0;i<EVR_SLOTS;i++) evrDriverReset(&r->cars[i],i==0);
    r->s.timeoutStamp=0.0f;
    mirrorPlayer(r);
}

unsigned rsLineCross(RulesSession *r, int car, float fraction, int sectors, float now)
{
    if (car<0 || car>=EVR_SLOTS) return 0;
    unsigned out=evrLineCross(&r->s,r->cars,car,fraction,sectors,1,now);
    if (car==0) mirrorPlayer(r);
    return out;
}

void rsSnapshotPlaces(RulesSession *r)
{
    evrCircuitPlaces(&r->s,r->cars,r->byPlace);
    r->s.singlePlace=r->cars[0].place;
}

void rsStartCircuit(RulesSession *r)
{
    evrRaceStart(&r->s,&r->hooks);
    evrClockEnable(&r->s);
    r->circuitRunning=true;
}

void rsTick(RulesSession *r, int ticks)
{
    for (int i=0;i<ticks;i++) {
        int32_t was=r->s.timedOut;
        evrClockTick(&r->s,&r->hooks);
        if (!was && r->s.timedOut) r->cars[0].ended=1;
    }
}

void rsSetPlace(RulesSession *r, int circuit, int slot, int place)
{
    if (circuit>=0 && circuit<EVR_MAX_CIRCUITS && slot>=0 && slot<7) r->s.place[circuit][slot]=place;
}

void rsDispatch(RulesSession *r)
{
    EventResultState *s=&r->s;
    int32_t m=s->mode;   /* live mode G+0xd8, as the dispatch of 0x8c0c35dc */
    bool completed=s->completed!=0;
    if (m==M_TIME_ATTACK || completed) s->record.flags|=4;
    switch (m) {
    case M_HOTLAP: evrWriteHotlap(s,&r->hooks); break;
    case M_TIMED_RUN: evrWriteTimedRun(s,&r->hooks); break;
    case M_ONE_ON_ONE:
        if (completed) evrStandings(s);
        evrWriteOneOnOne(s);
        break;
    case M_STREET_RACE:
        if (completed) { evrStandings(s); evrWriteStreetRace(s,&r->hooks); }
        break;
    case M_CHALLENGE: evrWriteChallenge(s); break;
    default: break;
    }
}

bool rsFinishCircuit(RulesSession *r)
{
    rsDispatch(r);
    r->circuitRunning=false;
    bool last=(uint32_t)r->s.circuitIndex+1u==(uint32_t)r->s.stage.circuits;
    if (last) r->finished=true;
    return last;
}

bool rsContinues(const RulesSession *r)
{
    const EventResultState *s=&r->s;
    if (!(s->record.flags&4)) return false;
    if (s->stage.mode==M_TIMED_RUN && s->clockLeft==0) return false;
    return (uint32_t)s->circuitIndex+1u<(uint32_t)s->stage.circuits;
}

bool rsAdvance(RulesSession *r)
{
    if ((uint32_t)r->s.circuitIndex+1u>=(uint32_t)r->s.stage.circuits) return false;
    r->s.circuitIndex++;
    return true;
}
