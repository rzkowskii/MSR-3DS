#include "event_session.h"
#include "kudos_asset.h"
#include "kudos_setup.h"
#include "race_start.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The CHALLENGE types judged from the other cars' progress. */
static bool fieldType(int subtype)
{
    return subtype==CHALLENGE_OVERTAKE || subtype==CHALLENGE_LAP;
}

bool evsHandles(const EventSetup *s)
{
    if (s->raceIndex<0 || s->chapter<0 || !s->circuitCount || s->circuitCount>EVR_MAX_CIRCUITS) return false;
    if (s->mode==EVENT_HOTLAP || s->mode==EVENT_TIMED_RUN) return true;
    if (s->mode==EVENT_CHALLENGE) {
        if (s->circuitCount!=1) return false;
        if (fieldType(s->subtype)) return s->opponentCount>0 && s->opponentCount<EVS_CARS;
        return s->subtype>=CHALLENGE_TOPSPEED && s->subtype<=CHALLENGE_AVERAGESPLITSPEED && !s->opponentCount;
    }
    return (s->mode==EVENT_ONE_ON_ONE || s->mode==EVENT_STREET_RACE) &&
           s->opponentCount>0 && s->opponentCount<EVS_CARS;
}

bool evsOwnsResult(const EventSession *e)
{
    int mode=e->rules.s.stage.mode;
    return e->active && (mode==EVENT_ONE_ON_ONE || mode==EVENT_STREET_RACE || mode==EVENT_CHALLENGE);
}

static int32_t challengeDefault(const EventSetup *s, bool mph)
{
    /* Pre-race page 0x8c065a70: (int) Overtake; 0x8c065a8a: stage +0x14. */
    if (s->subtype==CHALLENGE_LAP) return s->slowMs;
    if (s->subtype==CHALLENGE_OVERTAKE) return (int32_t)s->param;
    volatile float v=s->param;
    if (mph) { union { uint32_t u; float f; } k={0x3fcdfd8bu}; v=v/k.f; }
    return (int32_t)v;
}

int32_t evsRequest(const EventSetup *s, int32_t handicap, int32_t chosen, bool mph,
                   uint8_t savedFlags, int16_t savedField2)
{
    if (s->mode==EVENT_ONE_ON_ONE) return handicap<-60 ? -60 : handicap>60 ? 60 : handicap;
    if (s->mode==EVENT_CHALLENGE) return chosen>0 ? chosen : challengeDefault(s,mph);
    if (s->mode!=EVENT_STREET_RACE) return 0;
    if (chosen>0) return chosen;
    if (savedFlags&8) return savedField2;
    /* One circuit: the finishing place, default = number of opponents.
     * Several: the points, default = the Points threshold (stage +0x14). */
    return s->circuitCount<2 ? (int32_t)s->opponentCount : s->requested;
}

void evsObjective(const EventSetup *s, int32_t request, bool mph, char *text, size_t capacity)
{
    if (s->mode==EVENT_ONE_ON_ONE) snprintf(text,capacity,"ONE ON ONE %+ld S",(long)request);
    else if (s->mode==EVENT_CHALLENGE && s->subtype==CHALLENGE_OVERTAKE)
        snprintf(text,capacity,"OVERTAKE %ld",(long)request);
    else if (s->mode==EVENT_CHALLENGE && s->subtype==CHALLENGE_LAP)
        snprintf(text,capacity,"LAP RIVAL IN %ld:%02ld",(long)(request/60000),(long)(request/1000%60));
    else if (s->mode==EVENT_CHALLENGE)
        snprintf(text,capacity,"%s %ld %s",s->subtype==CHALLENGE_TOPSPEED ? "TOP SPEED" :
                 s->subtype==CHALLENGE_TOPSPLITSPEED ? "SPLIT SPEED" : "AVERAGE SPLIT",
                 (long)request,mph ? "MPH" : "KM/H");
    else if (s->circuitCount>1) snprintf(text,capacity,"SCORE %ld POINTS",(long)request);
    else snprintf(text,capacity,"FINISH PLACE %ld OR BETTER",(long)request);
}

void evsSetUnits(EventSession *e, bool mph)
{
    e->rules.s.mph=mph;
}

void evsSetJoker(EventSession *e, bool joker)
{
    e->joker=joker;
    if (joker) e->rules.s.record.flags|=0x10u;
    else e->rules.s.record.flags&=(uint8_t)~0x10u;
}

void evsChallengeScoreInputs(EventSession *e, const EventSetup *setup, const KudosContext *k)
{
    e->scoreInputs=k && setup->chapter>=0 && k->chapter==kudosChapterByte(setup->chapter,KUDOS_CHAPTER_INDEX);
    if (!e->scoreInputs) return;
    /* Speed reads the car, the chapter and Speed (+0x1c); OVERTAKE also
     * MaxOvertake (+0x18); LAP the thresholds +0x14 and +0x18. A CHALLENGE
     * header sets +0x18 to 25 and MaxOvertake= replaces it (E7-c). */
    e->context=(EventRulesContext){.mode=EVENT_CHALLENGE,.subtype=setup->subtype,.circuitCount=1,
        .chapter=k->chapter,.chapterCount=k->chapterCount,.playerScale=k->carScale,
        .timeAdjustment=k->timeAdjustment,.chapterAdjustment=k->chapterAdjustment,
        .slowMs=setup->slowMs,.targetMs=setup->maxOvertake ? setup->maxOvertake : 25,.challengeParam=setup->param};
}

const char *evsScoreBlocker(const EventSession *e, const EventSetup *setup, bool soloReady)
{
    /* Chapter HOTLAP and TIMED RUN: without inputs a pass would be stored and never credited. */
    if (setup->chapter>=0 && (setup->mode==EVENT_HOTLAP || setup->mode==EVENT_TIMED_RUN))
        return soloReady ? NULL : "Score data missing for this race and car";
    if (setup->mode!=EVENT_ONE_ON_ONE && setup->mode!=EVENT_STREET_RACE && setup->mode!=EVENT_CHALLENGE)
        return NULL;
    return e->scoreInputs ? NULL : "Score data missing for this race and car";
}

bool evsLoadScoreInputs(EventSession *e, const EventSetup *setup, const uint8_t *circuitLaps,
                        const KudosCars *cars, const char *path, uint32_t eventHash, uint32_t meshHash)
{
    EventRulesContext c={.mode=setup->mode,.subtype=setup->subtype,.circuitCount=setup->circuitCount,
        .pointsPerCircuit=10};
    c.slowMs=setup->requested ? setup->requested : setup->slowMs;   /* stage +0x14 */
    c.targetMs=setup->slowMs;                                        /* stage +0x18 */
    for (unsigned i=0;i<setup->circuitCount && i<EVENTRULES_MAX_CIRCUITS;i++) c.circuitLaps[i]=circuitLaps[i];
    bool ready=cars && cars->rivals==(int)setup->opponentCount && cars->rivals<=KUDOS_ASSET_RIVALS;
    if (ready) {
        c.opponentCount=(uint8_t)cars->rivals;
        c.chapter=kudosChapterByte(setup->chapter,KUDOS_CHAPTER_INDEX);
        c.chapterCount=cars->chapterCount;
        c.playerScale=cars->player;
        for (int i=0;i<cars->rivals;i++) c.opponentScale[i]=cars->rival[i];
    } else {
        ready=kudosOpponentsLoad(&c,path,eventHash,meshHash,setup->opponentCount,
                              kudosChapterByte(setup->chapter,KUDOS_CHAPTER_INDEX));
    }
    if (!setup->circuitIndex) {
        e->scoreInputs=ready;
        e->context=c;
    } else {
        e->scoreInputs=e->scoreInputs && ready && c.playerScale==e->context.playerScale &&
                       c.chapterCount==e->context.chapterCount;
    }
    return ready;
}

/* 0x8c0982a0 as the time-out uses it: any nonzero end stamp. */
static float endStamp(void *user)
{
    const EventSession *e=user;
    return 1.0f+(float)e->rules.s.globalMs/1000.0f;
}

static void liveRules(void *user)
{
    EventSession *e=user;
    challengeTick(&e->rules.s,&e->challenge,&e->tickInput);
}

void evsBegin(EventSession *e, const EventSetup *setup, int32_t request,
              uint8_t savedFlags, int16_t savedField2, int32_t savedValue4)
{
    static const int32_t points[EVR_SLOTS]={10,6,4,3,2,1};   /* 0x8c1176bc */
    bool scoreInputs=e->scoreInputs;
    EventRulesContext context=e->context;
    memset(e,0,sizeof *e);
    e->scoreInputs=scoreInputs;
    e->context=context;
    if (!evsHandles(setup)) return;
    EventResultState initial={0};
    initial.stage.mode=setup->mode;
    initial.stage.subtype=setup->subtype;
    initial.stage.opponents=(uint8_t)setup->opponentCount;
    initial.stage.circuits=setup->circuitCount;
    /* Stage +0x14 is Points when present, else Time; +0x18 is Time (E7-c). */
    initial.stage.time14=setup->requested ? setup->requested : setup->slowMs;
    initial.stage.time18=setup->slowMs;
    initial.mode=setup->mode;
    initial.subtype=setup->subtype;
    initial.carCount=(int32_t)setup->opponentCount+1;
    initial.raceIndex=setup->raceIndex;
    initial.reqMargin=setup->mode==EVENT_ONE_ON_ONE ? request : 0;
    initial.reqPlace=setup->mode==EVENT_STREET_RACE ? request : 0;
    initial.reqChallenge=setup->mode==EVENT_CHALLENGE ? request : 0;
    initial.record=(EvrRecord){.flags=savedFlags,.field2=savedField2,.value4=savedValue4};
    memcpy(initial.pointsTable,points,sizeof points);
    const EventResultHooks hooks={.timestamp=endStamp,.challengeTick=liveRules,.user=e};
    rsBegin(&e->rules,&initial,&hooks);
    e->raceIndex=setup->raceIndex;
    e->request=request;
    e->active=true;
}

void evsStartCircuit(EventSession *e, const EventSetup *setup, EventConfig *config)
{
    if (!e->active) return;
    e->rules.s.circuitIndex=setup->circuitIndex;
    e->rules.s.splitCount=(int32_t)config->laps;
    e->rules.s.frameRate=config->refresh/(float)config->blanks;
    e->rules.s.frameCount=1;
    if (setup->mode==EVENT_CHALLENGE) {
        /* Event start and Restart Race: 0x8c052b48 and the cleared fail flag. */
        memset(&e->challenge,0,sizeof e->challenge);
        memset(&e->tickInput,0,sizeof e->tickInput);
        e->hostGain=0.0f;
        e->held=false;
        challengeReset(&e->rules.s,&e->challenge);
        e->rules.s.failFlag=0;
        e->rules.s.globalMs=0;
        e->blind=false;
    }
    rsStartCircuit(&e->rules);
    if (e->joker) e->rules.s.record.flags|=0x10u;
    rsLoadCircuit(&e->rules);
    e->resultReady=e->placesUnknown=e->quit=false;
    e->place=e->points=0;
    if (setup->mode==EVENT_ONE_ON_ONE || setup->mode==EVENT_STREET_RACE)
        config->countdownMs=(uint32_t)(e->rules.s.startOffset[0]*1000.0f);
}

void evsQuickGrid(EventSession *e, EventConfig *config, float playerDelay, float opponentDelay)
{
    memset(e,0,sizeof *e);
    e->quickGrid=true;
    e->raceIndex=-1;
    e->rules.s.startOffset[0]=playerDelay;
    for (int i=1;i<EVS_CARS;i++) e->rules.s.startOffset[i]=opponentDelay;
    config->countdownMs=(uint32_t)(playerDelay*1000.0f);
}

bool evsCarReleased(const EventSession *e, const RaceEvent *event, int slot)
{
    if ((!e->active && !e->quickGrid) || slot<0 || slot>=EVS_CARS) return false;
    RaceStart next=event->start;
    if (!raceStartTimer(&next,event->config.refresh/(float)event->config.blanks,false)) return false;
    raceStartPresentation(&next);
    return !raceStartHeld(&next,e->rules.s.startOffset[slot]);
}

/* Host harness only (getenv is NULL on the console): MSR_HOST_SPEED holds the
 * speed the rules read, in km/h. */
static void hostSpeed(float rate, float *x, float *z)
{
    const char *text=getenv("MSR_HOST_SPEED");
    if (!text) return;
    *x=(float)atof(text)*1000.0f/(3600.0f*rate);
    *z=0;
}

/* OVERTAKE and LAP inputs from the AI's records. False when a car has none. */
static bool progressInput(EventSession *e, const EvsProgress *p, ChallengeTickInput *in)
{
    const EventResultState *s=&e->rules.s;
    if (!p || p->cars!=s->carCount || p->cars>CHALLENGE_CARS || !(p->trackLength>0.0f)) return false;
    in->trackLength=p->trackLength;
    for (int i=0;i<p->cars;i++) {
        if (!p->record[i]) return false;
        memcpy(&in->routeDistance[i],p->record[i]+0x38,4);
        in->lap[i]=(int8_t)p->record[i][0x128];
    }
    /* Host harness only (getenv is NULL on the console): MSR_HOST_GAIN moves
     * the player's progress ahead of the car by that many km/h, so that a pass
     * can be driven past the real opponents. */
    const char *gain=getenv("MSR_HOST_GAIN");
    if (gain) {
        if (s->raceRunning && s->timeoutStamp==0.0f) e->hostGain+=(float)atof(gain)/(3.6f*s->frameRate);
        float all=(float)in->lap[0]*p->trackLength+in->routeDistance[0]+e->hostGain;
        int laps=(int)(all/p->trackLength);
        if (laps>100) laps=100;
        in->lap[0]=(int8_t)laps;
        in->routeDistance[0]=all-(float)laps*p->trackLength;
    }
    /* Judge the records of the update before and keep these for the next one. */
    for (int i=0;i<p->cars;i++) {
        float distance=in->routeDistance[i];
        int8_t lap=in->lap[i];
        if (e->held) { in->routeDistance[i]=e->heldDistance[i]; in->lap[i]=e->heldLap[i]; }
        e->heldDistance[i]=distance;
        e->heldLap[i]=lap;
    }
    e->held=true;
    return true;
}

void evsDriveTick(EventSession *e, const RaceEvent *event, bool crossed, const uint8_t *car, int16_t penaltyB,
                  const EvsProgress *progress)
{
    if (!e->active || e->resultReady || e->rules.s.mode!=EVENT_CHALLENGE) return;
    EventResultState *s=&e->rules.s;
    float x=0,z=0;
    if (car) { memcpy(&x,car+0x40,4); memcpy(&z,car+0x48,4); }
    else if (event->phase==EVENT_RACING) e->blind=true;
    hostSpeed(s->frameRate,&x,&z);
    if (getenv("MSR_HOST_BLIND") && event->phase==EVENT_RACING) e->blind=true;   /* host harness only: the no-result path */
    s->raceRunning=event->start.go || !event->config.countdownMs;
    e->tickInput=(ChallengeTickInput){.velX=x,.velZ=z,.penaltyB=penaltyB,   /* FailDamage: 0 in retail */
        .playerFirstCrossMs=e->rules.cars[0].firstCrossMs};
    if (fieldType(s->subtype) && !progressInput(e,progress,&e->tickInput) && event->phase==EVENT_RACING)
        e->blind=true;
    rsTick(&e->rules,1);
    /* Host harness only: the same held clock as event_kind.c (MSR_HOST_VALUE),
     * for the types that end by laps. */
    if (getenv("MSR_HOST_VALUE") && (s->subtype==CHALLENGE_TOPSPLITSPEED || s->subtype==CHALLENGE_AVERAGESPLITSPEED) &&
        !s->timedOut)
        s->clockLeft=(int32_t)atol(getenv("MSR_HOST_VALUE"));
    if (s->completed) e->rules.cars[0].finished=1;   /* one word in the original */
    if (!crossed) return;
    unsigned out=rsLineCross(&e->rules,0,0.0f,3,endStamp(e));
    if (out&EVR_CROSS_IGNORED) return;
    /* D+0x4c carries the interpolated crossing time (0x8c07e38c): take the
     * ledger's fraction of this tick. LAP counts its time from it. */
    if (out&EVR_CROSS_FIRST)
        e->rules.cars[0].firstCrossMs=s->globalMs+(event->crossingMs-event->clock);
    if (out&EVR_CROSS_LAP) challengeLapEnd(s,&e->challenge);
    challengeCrossSample(s,x,z,e->rules.cars[0].lap,e->rules.cars[0].sector);
}

int32_t evsChallengeValue(const EventSession *e)
{
    const EventResultState *s=&e->rules.s;
    if (fieldType(s->subtype)) return s->challengeCount;
    volatile float v=s->subtype==CHALLENGE_AVERAGESPLITSPEED ? s->speedSum : s->topSpeed;
    if (s->mph) { union { uint32_t u; float f; } k={0x3fcdfd8bu}; v=v/k.f; }
    return (int32_t)v;
}

bool evsChallengeCounter(const EventSession *e, EvsChallengeCounter *out)
{
    const EventResultState *s=&e->rules.s;
    *out=(EvsChallengeCounter){0};
    if (!e->active || s->mode!=EVENT_CHALLENGE) return false;
    /* 0x8c05346e, drawn each frame while the fail flag (0x8c18621c = G+0x1d8) is clear (qa/evidence/E26, E27). */
    if (s->subtype==CHALLENGE_OVERTAKE) {
        out->kind=EVS_COUNTER_OVERTAKE;
        out->label="Overtaken";
        out->current=(int32_t)s->challengeCount;
        out->target=(int32_t)s->reqChallenge;
        out->remaining=out->target>out->current ? out->target-out->current : 0;
        out->visible=!s->failFlag;
        return true;
    }
    if (s->subtype==CHALLENGE_LAP) {
        out->kind=EVS_COUNTER_LAPPED;
        out->label="Car has been lapped";
        out->current=(int32_t)s->challengeCount;
        out->target=(int32_t)s->reqChallenge;
        out->remaining=-1;
        out->visible=!s->failFlag && s->challengeCount!=0;
        return true;
    }
    return false;
}

bool evsChallengeLive(const EventSession *e, char *text, size_t capacity)
{
    EvsChallengeCounter c;
    if (!capacity || !evsChallengeCounter(e,&c) || !c.visible) return false;
    if (c.kind==EVS_COUNTER_OVERTAKE) snprintf(text,capacity,"%s %d / %d",c.label,(int)c.current,(int)c.target);
    else snprintf(text,capacity,"%s",c.label);
    return true;
}

/* True when opponent i is ahead of the player in the race order D+0x1f4. */
static bool ahead(const EvsGrid *g, int i, bool playerFinished)
{
    if (playerFinished) return g->finished[i] && g->finishMs[i]<g->finishMs[0];
    /* A quit: only real crossings; a car level on crossings counts as ahead,
     * so an abandoned race never claims a lead it cannot show. */
    return g->finished[i] || g->gates[i]>=g->gates[0];
}

static void order(EventSession *e, const EvsGrid *g, bool playerFinished)
{
    EvrDriver *cars=e->rules.cars;
    int playerPosition=0;
    for (int i=1;i<g->cars;i++) playerPosition+=!g->known || ahead(g,i,playerFinished);
    for (int i=1;i<g->cars;i++) {
        bool front=!g->known || ahead(g,i,playerFinished);
        int position=front ? 0 : playerPosition+1;
        for (int j=1;j<g->cars;j++) {
            if (j==i || (!g->known || ahead(g,j,playerFinished))!=front) continue;
            bool before=g->finished[j]!=g->finished[i] ? g->finished[j] :
                        g->finished[i] ? (g->finishMs[j]<g->finishMs[i] || (g->finishMs[j]==g->finishMs[i] && j<i)) :
                        (g->gates[j]>g->gates[i] || (g->gates[j]==g->gates[i] && j<i));
            position+=before;
        }
        cars[i].position=position;
        cars[i].ended=cars[i].finished=g->known && g->finished[i];
        cars[i].place=cars[i].ended ? position+1 : 0;
    }
    cars[0].position=playerPosition;
    cars[0].ended=cars[0].finished=playerFinished;
    cars[0].place=playerFinished ? playerPosition+1 : 0;
}

/* Host harness only (getenv is NULL on the console): MSR_HOST_PLACES gives the
 * player's finishing place on each circuit ("1,3"), or "unknown". */
static void hostPlaces(EventSession *e, EvsGrid *g)
{
    const char *text=getenv("MSR_HOST_PLACES");
    if (!text) return;
    if (!strcmp(text,"unknown")) { g->known=false; return; }
    for (int skip=e->rules.s.circuitIndex;skip>0 && *text;text++) if (*text==',') skip--;
    int place=atoi(text);
    if (place<1 || place>g->cars) return;
    g->known=true;
    for (int i=1;i<g->cars;i++) {
        g->finished[i]=i<place;
        g->finishMs[i]=i<place ? g->finishMs[0]-(place-i) : 0;
        g->gates[i]=0;
    }
}

bool evsFinishCircuit(EventSession *e, const EventKind *kind, const RaceEvent *event,
                      const EventConfig *config, const EvsGrid *input)
{
    if (!e->active) return false;
    EventResultState *s=&e->rules.s;
    if (s->mode==EVENT_CHALLENGE) {
        /* The live state is the result: nothing comes from the lap ledger. */
        e->resultReady=false;
        e->placesUnknown=e->blind || (kind->timedOut && !s->timedOut);
        if (e->placesUnknown) { e->active=false; return false; }
        /* The split-speed types are judged by the tick after the end (0x8c052bac). */
        if (s->timeoutStamp!=0.0f) rsTick(&e->rules,1);
        e->quit=!s->timedOut;
        rsDispatch(&e->rules);
        e->record=(EventRulesRecord){.flags=s->record.flags,.field2=s->record.field2,.value4=s->record.value4};
        e->resultReady=true;
        return false;
    }
    eventKindResultState(kind,event,config,s);
    bool completed=s->completed!=0;
    /* A TIMED RUN expiry is a natural end, not a quit. */
    e->quit=!completed && !kind->timedOut;
    e->resultReady=false;
    e->placesUnknown=false;
    if (s->mode==EVENT_ONE_ON_ONE || s->mode==EVENT_STREET_RACE) {
        EvsGrid grid=*input;
        if (grid.cars!=s->carCount) { grid.cars=s->carCount; grid.known=false; }
        hostPlaces(e,&grid);
        if (!grid.known && completed) { e->placesUnknown=true; e->active=false; return false; }
        order(e,&grid,completed);
        rsSnapshotPlaces(&e->rules);
    }
    rsDispatch(&e->rules);
    e->record=(EventRulesRecord){.flags=s->record.flags,.field2=s->record.field2,.value4=s->record.value4};
    e->place=s->singlePlace;
    e->points=0;
    if (completed)
        for (int i=0;i<s->carCount && i<EVR_SLOTS;i++)
            if (s->order[i]==0) { e->points=s->points[i]; break; }
    e->resultReady=true;
    /* 0x8c0c7cf6: the record flags and the clock decide; a quit leaves flag 4 clear. */
    return !e->quit && rsContinues(&e->rules);
}

bool evsScore(const EventSession *e, const EventKudos *kudos, EventRulesRecord *record,
              EventRulesScore *score)
{
    if (!e->resultReady) return false;
    EventRulesContext context=e->context;
    bool passed=(e->record.flags&(4|EVENT_RULES_TARGET_MET))==(4|EVENT_RULES_TARGET_MET);
    if (!e->scoreInputs) {
        /* -25 and -50 read no car or circuit data. */
        if (passed) return false;
        memset(&context,0,sizeof context);
        context.mode=e->rules.s.stage.mode;
        context.chapter=0;
        context.chapterCount=1;
        context.playerScale=1.0f;
    }
    *record=e->record;
    EventKudos counters=*kudos;
    eventKudosHostCounters(&counters);
    return eventKudosScoreKind(&counters,&context,record,score);
}
