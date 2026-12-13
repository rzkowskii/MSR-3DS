#include "event_kudos.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void eventKudosHostCounters(EventKudos *state)
{
    const char *text=getenv("MSR_HOST_COUNTERS");
    int points,chains,a,b;
    if (!text || sscanf(text,"%d,%d,%d,%d",&points,&chains,&a,&b)!=4) return;
    state->style.points=state->style.anchor=(int16_t)points;   /* no chain left open */
    state->style.chains=(int16_t)chains;
    state->contact.penaltyA=(int16_t)a;
    state->contact.penaltyB=(int16_t)b;
}

/* Host harness only: MSR_HOST_STYLELOG=<file> writes one line per call of the two live counter writers with
 * their exact inputs and the counters before and after (floats as hex), so tools/check_kudos_live.py can
 * replay the stream through the original code (qa/evidence/E25-live-kudos-counters.md). */
static FILE *liveLog(void)
{
    static int opened;
    static FILE *file;
    if (!opened) {
        const char *path=getenv("MSR_HOST_STYLELOG");
        opened=1;
        file=path ? fopen(path,"w") : NULL;
    }
    return file;
}

/* Host harness only: MSR_HOST_WEAVE="amplitude,period[,handbrake]" adds a triangle wave (pad units, period in
 * updates) to the scripted driver's steering; with a third value of 1 the handbrake is also held for the quarter
 * period at each peak. The real vehicle then slides and touches walls and the live counters move. */
static bool hostHandbrake;
float eventKudosHostSteer(float steer)
{
    static int parsed;
    static float amplitude;
    static unsigned period,tick,brake;
    if (!parsed) {
        const char *text=getenv("MSR_HOST_WEAVE");
        float a;
        unsigned p,b=0;
        parsed=1;
        if (text && sscanf(text,"%f,%u,%u",&a,&p,&b)>=2 && p>=4) {amplitude=a;period=p;brake=b;}
    }
    if (!period) return steer;
    unsigned phase=tick++%period;
    float wave=phase<period/2 ? (float)phase/(period/2) : (float)(period-phase)/(period-period/2);
    hostHandbrake=brake && phase>=period/4 && phase<period/2;
    steer+=amplitude*(4*wave-2)/2;
    return steer>1 ? 1 : steer<-1 ? -1 : steer;
}
bool eventKudosHostHandbrake(void)
{
    return hostHandbrake;
}

void eventKudosRestart(EventKudos *state)
{
    KudosClock clock=state->clock;
    memset(state,0,sizeof *state);
    state->clock=clock;
    state->inputsKnown=true;
    kudosRecordBegin(&state->record,false);
}
void eventKudosNextCircuit(EventKudos *state,const EventKudos *previous)
{
    state->style.points=previous->style.points;
    state->style.chains=previous->style.chains;
    state->style.anchor=previous->style.anchor;
    state->contact.penaltyA=previous->contact.penaltyA;
    state->contact.penaltyB=previous->contact.penaltyB;
    state->inputsKnown=previous->inputsKnown;
}
void eventKudosBefore(EventKudos *state,const RaceEvent *event,bool paused,
                       bool sceneRunning,bool contactKnown,uint16_t flags,
                       int16_t classification,int32_t progress)
{
    state->paused=paused;
    if (!kudosClockTick(&state->clock,event->config.refresh,paused)) state->inputsKnown=false;
    if (state->finalized || paused) return;
    if (!contactKnown && sceneRunning && event->phase==EVENT_RACING) state->inputsKnown=false;
    if (!state->inputsKnown) return;
    state->contact.progress=progress;
    const bool eligible=sceneRunning && event->phase==EVENT_RACING;
    const KudosContact was=state->contact;
    const bool ok=kudosContactFrame(&state->contact,state->clock.seconds,flags,classification,eligible);
    FILE *log=liveLog();
    if (log) fprintf(log,"CONTACT %a %u %d %d %d %d %a %a %d %d | %d %d %d %a %a %d %d\n",
        (double)state->clock.seconds,(unsigned)flags,(int)classification,(int)eligible,(int)was.penaltyA,(int)was.penaltyB,
        (double)was.cooldown,(double)was.advantageStamp,(int)was.progress,(int)was.maxProgress,ok,
        (int)state->contact.penaltyA,(int)state->contact.penaltyB,(double)state->contact.cooldown,
        (double)state->contact.advantageStamp,(int)state->contact.progress,(int)state->contact.maxProgress);
    if (!ok) state->inputsKnown=false;
}
static bool finishEvent(EventKudos *state,const RaceEvent *event,const KudosContext *context,
                        int32_t resultMs,int32_t requestedTargetMs,const EventRulesRecord *timed,
                        const uint8_t *laps,unsigned circuitCount,
                        KudosVector basis,KudosVector velocity,bool sceneRunning)
{
    if (state->finalized || state->paused) return false;
    if (state->inputsKnown) {
        const KudosStyle was=state->style;
        const bool contact=state->contact.cooldown!=0;
        const int16_t split=event->phase==EVENT_COUNTDOWN || event->phase==EVENT_APPROACH ? -1 : (int16_t)event->split;
        const bool ok=kudosStyleMotion(&state->style,basis,velocity,event->config.refresh,contact,split,
                                       sceneRunning,event->phase==EVENT_RESULTS);
        FILE *log=liveLog();
        if (log) fprintf(log,"STYLE %d %d %d %a %a %a %a %a %a %a %a %d %d %d %d | %d %d %d %d %a\n",
            (int)was.points,(int)was.chains,(int)was.anchor,(double)was.accumulator,
            (double)basis.x,(double)basis.y,(double)basis.z,(double)velocity.x,(double)velocity.y,(double)velocity.z,
            (double)event->config.refresh,(int)contact,(int)split,(int)sceneRunning,(int)(event->phase==EVENT_RESULTS),
            ok,(int)state->style.points,(int)state->style.chains,(int)state->style.anchor,(double)state->style.accumulator);
        if (!ok) state->inputsKnown=false;
    }
    if (event->phase!=EVENT_RESULTS) return false;
    state->finalized=true;
    eventKudosHostCounters(state);
    /* Failed-event totals do not use counters. Successful totals require every
     * supplied category and numeric update to have remained supported. */
    KudosRecord candidate=state->record;
    if (timed && context && laps && circuitCount>0 && circuitCount<=EVENTRULES_MAX_CIRCUITS &&
        context->targetMs==(int32_t)event->config.targetMs &&
        timed->field2>0 && timed->value4>=0 && timed->value4<=timed->field2*100 &&
        (state->inputsKnown || !(timed->flags&EVENT_RULES_TARGET_MET))) {
        EventRulesRecord record=*timed;
        record.flags|=candidate.flags & 0x91u;
        record.styleTenBits=(uint16_t)state->style.points&1023;
        record.styleSixBits=(uint8_t)state->style.chains&63;
        record.penaltyA=(uint8_t)state->contact.penaltyA;
        record.penaltyB=(uint8_t)state->contact.penaltyB;
        EventRulesContext rules={.mode=EVENT_TIMED_RUN,.circuitCount=(uint8_t)circuitCount,.chapter=context->chapter,
            .slowMs=context->slowMs,.targetMs=context->targetMs,
            .playerScale=context->carScale,.chapterCount=context->chapterCount,
            .timeAdjustment=context->timeAdjustment,.chapterAdjustment=context->chapterAdjustment};
        for (unsigned i=0;i<circuitCount;i++) rules.circuitLaps[i]=laps[i];
        EventRulesScore score;
        if (eventRulesScore(&rules,&record,&score) &&
            (score.outcome==EVENTRULES_PASSED || score.outcome==EVENTRULES_FAILED)) {
            candidate.flags=record.flags;
            candidate.requestedTargetHundreds=record.field2;
            candidate.timeMs=record.value4;
            kudosRecordCounters(&candidate,record.styleTenBits,record.styleSixBits,record.penaltyA,record.penaltyB);
            state->record=candidate;
            state->score=(KudosScore){score.event,score.style,score.penalty,score.total,score.tenths,
                score.outcome==EVENTRULES_PASSED ? KUDOS_PASSED : KUDOS_FAILED};
            state->scored=true;
            return true;
        }
    }
    if (!timed && context && event->completed==event->config.laps && context->targetMs==(int32_t)event->config.targetMs &&
        (state->inputsKnown || resultMs>requestedTargetMs) &&
        kudosRecordFinish(&candidate,true,resultMs,requestedTargetMs,
            (uint16_t)state->style.points,(uint16_t)state->style.chains,
            (uint16_t)state->contact.penaltyA,(uint16_t)state->contact.penaltyB) &&
        kudosHotlap(context,&candidate,&state->score)) {
        state->record=candidate;
        state->scored=true;
    } else {
        kudosRecordFinishUnscored(&state->record,event->bestMs,requestedTargetMs);
    }
    return true;
}


bool eventKudosAfter(EventKudos *state,const RaceEvent *event,const KudosContext *context,
                     int32_t resultMs,KudosVector basis,KudosVector velocity,bool sceneRunning)
{
    return eventKudosAfterHotlap(state,event,context,resultMs,(int32_t)event->config.targetMs,
                                basis,velocity,sceneRunning);
}

bool eventKudosAfterHotlap(EventKudos *state,const RaceEvent *event,const KudosContext *context,
                           int32_t resultMs,int32_t requestedTargetMs,KudosVector basis,
                           KudosVector velocity,bool sceneRunning)
{
    return finishEvent(state,event,context,resultMs,requestedTargetMs,NULL,NULL,0,basis,velocity,sceneRunning);
}

bool eventKudosAfterTimedRun(EventKudos *state,const RaceEvent *event,const KudosContext *context,
                             const EventRulesRecord *timed,const uint8_t *laps,unsigned circuitCount,
                             KudosVector basis,KudosVector velocity,
                             bool sceneRunning)
{
    return finishEvent(state,event,timed ? context : NULL,0,(int32_t)event->config.targetMs,
                       timed,laps,circuitCount,basis,velocity,sceneRunning);
}

bool eventKudosScoreKind(const EventKudos *state,const EventRulesContext *context,
                         EventRulesRecord *record,EventRulesScore *score)
{
    if (!state || !context || !record || !score) return false;
    if ((record->flags&EVENT_RULES_TARGET_MET) && !state->inputsKnown) return false;
    EventRulesRecord candidate=*record;
    uint8_t raw[16]={0};
    raw[0]=candidate.flags;
    /* 0x8c0c3240 is called only in the completed branch of 0x8c0c35dc, which
     * sets flag 4 first: a record without flag 4 keeps its old counter bytes. */
    if ((candidate.flags&4) &&
        kudosRecordSerialize(raw,context->mode,(uint16_t)state->style.points,(uint16_t)state->style.chains,
            (uint16_t)state->contact.penaltyA,(uint16_t)state->contact.penaltyB)) {
        uint16_t style=(uint16_t)(raw[8]|(raw[9]<<8));
        candidate.styleTenBits=style&1023;
        candidate.styleSixBits=(uint8_t)(style>>10);
        candidate.penaltyA=raw[10];
        candidate.penaltyB=raw[11];
    }
    if (!eventRulesScore(context,&candidate,score)) return false;
    *record=candidate;
    return true;
}
