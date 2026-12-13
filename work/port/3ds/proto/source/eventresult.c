#include "eventresult.h"
#include <math.h>
#include <stddef.h>

/* Mode/Type numbers as in eventrules.h (static race +4 / +7). */
enum { M_HOTLAP=0, M_TIMED_RUN=1, M_TIME_ATTACK=2, M_ONE_ON_ONE=3, M_STREET_RACE=5,
       M_CHALLENGE=6, M_CAR_CHALLENGE=8 };
enum { T_TOPSPEED=5, T_TOPSPLITSPEED=6, T_AVERAGESPLITSPEED=7, T_OVERTAKE=9, T_LAP=10 };

static void report(const EventResultHooks *h, const char *what)
{
    if (h && h->error) h->error(h->user, what);
}

/* SH-4 ftrc: truncate toward zero; out of range saturates, NaN gives INT32_MIN. */
static int32_t ftrc(float x)
{
    if (isnan(x)) return INT32_MIN;
    if (x >= 2147483648.0f) return INT32_MAX;
    if (x <= -2147483648.0f) return INT32_MIN;
    return (int32_t)x;
}

/* 0x8c0987d4 as called here: r1 / r0, signed, rounded toward zero. */
static int32_t div100(int32_t v)
{
    return v/100;
}

void evrClockSetup(EventResultState *s)
{
    const EvrStage *st=&s->stage;
    switch (s->mode) {
    case M_TIME_ATTACK: s->timeAttackDst=s->timeAttackSrc; break;
    case M_TIMED_RUN: s->clockLeft=s->reqTimeLimit; s->clockBonus=0; break;
    case M_CHALLENGE:
        switch (s->subtype) {
        case 1: case 3: case 4: case 5: case 6: case 7: case 8: case T_OVERTAKE:
            s->clockLeft=st->time14; s->clockBonus=0; break;
        case T_LAP: s->clockLeft=s->reqChallenge; s->clockBonus=0; break;
        default: break;   /* NONE, DISTANCE: clock untouched */
        }
        break;
    case M_CAR_CHALLENGE: s->clockLeft=st->time14; s->clockBonus=0; break;
    default: break;
    }
    s->clockTotal=(int32_t)((uint32_t)s->clockLeft+(uint32_t)s->clockBonus);
}

void evrClockEnable(EventResultState *s)
{
    if (s->raceFlag2ee0) return;
    int32_t on=0;
    if (s->mode==M_TIMED_RUN) on=1;
    else if (s->mode==M_CHALLENGE)
        switch (s->subtype) { case 1: case 3: case 4: case 5: case 8: on=1; break; default: break; }
    s->clockEnabled=on;
}

static int32_t tickMs(const EventResultState *s)
{
    volatile float n=(float)s->frameCount;
    volatile float period=s->frameRate/n;
    volatile float ms=1000.0f/period;
    return ftrc(ms);
}

void evrClockTick(EventResultState *s, const EventResultHooks *h)
{
    s->globalMs=(int32_t)((uint32_t)s->globalMs+(uint32_t)tickMs(s));
    if (s->paused) return;
    if (s->clockEnabled && s->raceRunning) {
        s->clockLeft=(int32_t)((uint32_t)s->clockLeft-(uint32_t)tickMs(s));
        if (s->clockLeft<=0 && s->clockBonus) {
            s->clockLeft=(int32_t)((uint32_t)s->clockLeft+(uint32_t)s->clockBonus);
            s->clockBonus=0;
        }
        if (s->clockLeft<=0) {
            if (!s->timedOut) {
                if (h && h->timeoutHook) h->timeoutHook(h->user);
                s->timedOut=1;
                if (s->timeoutStamp==0.0f && h && h->timestamp) s->timeoutStamp=h->timestamp(h->user);
            }
            if (s->clockLeft<=0) s->clockLeft=0;
        }
    }
    if (h && h->challengeTick) h->challengeTick(h->user);
}

void evrRaceStart(EventResultState *s, const EventResultHooks *h)
{
    (void)h;
    for (int32_t i=0;i<s->carCount && i<EVR_SLOTS;i++) s->startOffset[i]=4.0f;
    if (s->circuitIndex==0) evrClockSetup(s);
    if (s->mode==M_ONE_ON_ONE) {
        volatile float m=(float)s->reqMargin;
        volatile float a=s->startOffset[0], b=s->startOffset[1];
        if (0.0f>m) {
            a=a+0.0f;
            volatile float give=(float)(int32_t)(0u-(uint32_t)s->reqMargin);
            b=b+give;
        } else {
            a=a+m;
            b=b+0.0f;
        }
        s->startOffset[0]=a; s->startOffset[1]=b;
    }
    for (int i=0;i<4;i++) s->startClear[i]=0;
    s->startClear2=0;
    uint8_t f=s->record.flags;
    f&=(uint8_t)~4u;
    if (s->circuitIndex==0) f&=(uint8_t)~0x10u;
    if (s->mode!=M_TIME_ATTACK) f&=(uint8_t)~8u;
    f|=3;
    s->record.flags=f;
}

bool evrValue(EventResultState *s, const EventResultHooks *h, int32_t *out)
{
    const EvrStage *st=&s->stage;
    switch (st->mode) {
    case M_HOTLAP:
        if (st->subtype==1) { *out=s->lapAverage; return true; }
        if (st->subtype==0) { *out=s->lapBest; return true; }
        if (st->subtype==5) {
            if (h && h->hotlapChallengeSync) h->hotlapChallengeSync(h->user, s->raceIndex);
            *out=s->lapBest; return true;
        }
        if (st->subtype>=2 && st->subtype<=4) { *out=s->lapBest; return true; }
        return false;
    case M_TIMED_RUN: *out=(int32_t)((uint32_t)s->clockLeft+(uint32_t)s->clockBonus); return true;
    case M_CAR_CHALLENGE: *out=s->lapBest; return true;
    default: report(h,"value: unknown mode"); *out=0; return true;
    }
}

int32_t evrRequested(const EventResultState *s)
{
    if (s->stage.mode==M_HOTLAP) return s->reqHotlap;
    if (s->stage.mode==M_TIMED_RUN) return s->reqTimeLimit;
    return s->stage.time14>=s->record.value4 ? s->record.value4 : s->stage.time14;
}

int32_t evrPlacePoints(const EventResultState *s, int32_t place0)
{
    if (s->mode==M_ONE_ON_ONE) return (int32_t)(1u-(uint32_t)place0);
    if (place0<0 || place0>=EVR_SLOTS) return 0;   /* outside the 6-entry table: not modelled */
    return s->pointsTable[place0];
}

void evrStandings(EventResultState *s)
{
    for (int i=0;i<EVR_SLOTS;i++) s->points[i]=0;
    for (int32_t i=0;i<s->carCount && i<EVR_SLOTS;i++) {
        for (int32_t j=0;j<=s->circuitIndex && j<EVR_MAX_CIRCUITS;j++) {
            int32_t p=s->place[j][i];
            s->points[i]=(int32_t)((uint32_t)s->points[i]+(uint32_t)evrPlacePoints(s,p-1));
        }
        s->order[i]=i;
    }
    bool swapped;
    do {
        swapped=false;
        for (int32_t k=0;k<s->carCount-1 && k+1<EVR_SLOTS;k++) {
            if (s->points[k]<s->points[k+1]) {
                int32_t t=s->points[k+1]; s->points[k+1]=s->points[k]; s->points[k]=t;
                t=s->order[k+1]; s->order[k+1]=s->order[k]; s->order[k]=t;
                swapped=true;
            }
        }
    } while (swapped);
}

bool evrWriteHotlap(EventResultState *s, const EventResultHooks *h)
{
    int32_t t;
    if (!evrValue(s,h,&t)) return false;
    s->record.value4=t;
    s->record.field2=(int16_t)div100(s->reqHotlap);
    if (!(t>s->reqHotlap)) s->record.flags|=8;
    return true;
}

bool evrWriteTimedRun(EventResultState *s, const EventResultHooks *h)
{
    int32_t v;
    if (!evrValue(s,h,&v)) return false;
    if (v==0) s->record.flags|=4;
    s->record.field2=(int16_t)div100(s->reqTimeLimit);
    if ((uint32_t)s->circuitIndex+1u==(uint32_t)s->stage.circuits) {
        s->record.value4=v;
        if (v!=0) s->record.flags|=8;
    }
    return true;
}

void evrClockObjective(EventResultState *s)
{
    if ((int32_t)((uint32_t)s->clockLeft+(uint32_t)s->clockBonus)>0) s->record.flags|=8;
}

void evrWriteOneOnOne(EventResultState *s)
{
    s->record.field2=(int16_t)s->reqMargin;
    int32_t n=s->stage.circuits;
    if ((uint32_t)s->circuitIndex+1u!=(uint32_t)n) return;
    int32_t wins=0;
    for (int32_t i=0;i<n && i<EVR_MAX_CIRCUITS;i++) if (s->place[i][0]==1) wins++;
    if (wins>(n>>1)) s->record.flags|=8;
}

void evrWriteStreetRace(EventResultState *s, const EventResultHooks *h)
{
    s->record.field2=(int16_t)s->reqPlace;
    int32_t n=s->stage.circuits;
    if ((uint32_t)s->circuitIndex+1u!=(uint32_t)n) return;
    if (n>1) {
        int32_t cars=s->carCount, i=0, slot=0;
        if (cars>0) {
            for (i=0;i<cars && i<EVR_SLOTS;i++) if (s->order[i]==0) { slot=i; break; }
        }
        if (i==cars) report(h,"street race: player not in standings");
        s->record.value4=s->points[slot];
        if (s->record.value4>=s->reqPlace) s->record.flags|=8;
    } else {
        s->record.value4=s->singlePlace;
        if (!(s->record.value4>s->reqPlace)) s->record.flags|=8;
    }
}

/* km/h -> mph divisor: literal 0x3fcdfd8b at 0x8c0c3424/0x8c0c3530 is 1.6093f, not 1.609344. */
static float mphDivisor(void)
{
    union { uint32_t u; float f; } k={0x3fcdfd8bu};
    return k.f;
}

static int32_t speedValue(const EventResultState *s, float v)
{
    volatile float x=v;
    if (s->mph) x=x/mphDivisor();
    int32_t r=ftrc(x);
    if (s->mph) r=(int32_t)((uint32_t)r|0x80000000u);
    return r;
}

void evrWriteChallenge(EventResultState *s)
{
    EvrRecord *r=&s->record;
    if (s->timedOut) r->flags|=4;
    int32_t want=s->reqChallenge;
    switch (s->subtype) {
    case T_TOPSPEED:
        r->field2=(int16_t)want;
        if (s->mph) r->field2=(int16_t)((uint16_t)r->field2|0x8000u);
        if (s->failFlag) break;
        r->flags|=8;
        r->value4=speedValue(s,s->topSpeed);
        break;
    case T_AVERAGESPLITSPEED: {
        r->field2=(int16_t)want;
        if (s->mph) r->field2=(int16_t)((uint16_t)r->field2|0x8000u);
        evrClockObjective(s);
        volatile float d=(float)(int32_t)((uint32_t)s->splitCount*3u);
        volatile float avg=s->speedSum/d;
        s->speedSum=avg;
        if (s->failFlag) { r->flags&=(uint8_t)~8u; break; }
        r->value4=speedValue(s,avg);
        break; }
    case T_TOPSPLITSPEED:
        r->field2=(int16_t)want;
        if (s->mph) r->field2=(int16_t)((uint16_t)r->field2|0x8000u);
        evrClockObjective(s);
        if (s->failFlag) { r->flags&=(uint8_t)~8u; break; }
        r->value4=speedValue(s,s->topSpeed);
        break;
    case T_OVERTAKE:
        r->field2=(int16_t)want;
        if (s->challengeCount>=want) { r->flags|=8; r->value4=s->challengeCount; }
        break;
    case T_LAP:
        r->field2=(int16_t)div100(want);
        if (s->challengeCount) { r->flags|=8; r->value4=s->challengeCount; }
        break;
    default: break;
    }
    if ((s->subtype==T_TOPSPEED || s->subtype==T_OVERTAKE || s->subtype==T_LAP) && s->clockLeft>0)
        r->flags&=(uint8_t)~0x0cu;
}

/* ---- E7 additions ---- */

void evrDriverReset(EvrDriver *d, int32_t human)
{
    *d=(EvrDriver){0};
    d->human=human;
    d->sector=-1;
    d->lap=-1;
    d->bestLapMs=EVR_NO_TIME;
}

/* Interpolated crossing time: (ms - tick) + trunc(tick * fraction), truncated. */
static int32_t crossMs(const EventResultState *s, float fraction)
{
    volatile float n=(float)s->frameCount;
    volatile float period=s->frameRate/n;
    volatile float tick=1000.0f/period;
    volatile float part=tick*fraction;
    volatile float base=(float)s->globalMs;
    base=base-tick;
    volatile float add=(float)ftrc(part);
    volatile float t=base+add;
    return ftrc(t);
}

static void firstCross(EventResultState *s, EvrDriver *d, int32_t now)   /* 0x8c07e1bc */
{
    d->firstCrossMs=d->lastCrossMs=d->lapStartMs=now;
    d->lap=(int16_t)(d->lap+1);
    d->sector=0;
    if (d->human) {
        /* the first crossing (re)sets the event clock enable G+0xd4 */
        if (s->mode==M_TIMED_RUN) s->clockEnabled=1;
        else if (s->mode==M_CHALLENGE)
            s->clockEnabled=(s->subtype>=1 && s->subtype<=10 && s->subtype!=2);
    }
    d->averageMs=0;
    d->lapsDone=0;
    d->bestLapMs=EVR_NO_TIME;
}

unsigned evrLineCross(EventResultState *s, EvrDriver *cars, int32_t car, float fraction,
                      int32_t sectors, int32_t humans, float now)
{
    EvrDriver *d=&cars[car];
    int32_t t=crossMs(s,fraction);
    int32_t limit=s->splitCount;
    unsigned out=0;
    if (d->sector==-1) { firstCross(s,d,t); return EVR_CROSS_FIRST; }
    if (limit!=0 && d->lap==limit) return EVR_CROSS_IGNORED;
    d->lastCrossMs=t;
    d->splitMs=(int32_t)((uint32_t)t-(uint32_t)d->lapStartMs);
    d->sector=(int16_t)(d->sector+1);
    if (d->sector!=sectors) return 0;

    /* lap statistics 0x8c07de7c */
    int32_t lapMs=d->splitMs;
    int32_t count=(int16_t)d->lapsDone+1;
    d->averageMs=(int32_t)((uint32_t)d->lastCrossMs-(uint32_t)d->firstCrossMs)/count;
    if (lapMs<d->bestLapMs) d->bestLapMs=lapMs;

    out|=EVR_CROSS_LAP;
    d->lapStartMs=t;
    d->sector=0;
    d->lap=(int16_t)(d->lap+1);
    d->lapsDone++;
    if (limit==0 || limit==d->lap) {
        if (limit!=0) d->ended=1;
        d->finished=1;
        out|=EVR_CROSS_FINISH;
        d->place=d->position+1;
        d->finishMs=t;
        bool over=false;
        if (d->human) {
            if (s->mode==M_CAR_CHALLENGE && d->splitMs<=evrRequested(s)) over=true;
            if (limit!=0) over=true;
        }
        if (over) {
            d->ended=1;
            s->clockEnabled=0;
            int32_t i=0;
            while (i<humans && cars[i].finished) i++;
            if (i==humans) s->timeoutStamp=now;
            out|=EVR_CROSS_HANDOVER;
        }
    }
    if (d->lap==32) d->lap=31;
    return out;
}

void evrCircuitPlaces(EventResultState *s, EvrDriver *cars, int32_t byPlace[EVR_SLOTS])
{
    int32_t c=s->circuitIndex, n=s->carCount;
    if (c<0 || c>=EVR_MAX_CIRCUITS) return;
    if (n>EVR_SLOTS) n=EVR_SLOTS;
    s->place[c][6]=(int32_t)((uint32_t)s->clockLeft+(uint32_t)s->clockBonus);
    int32_t key[EVR_SLOTS], slot[EVR_SLOTS];
    for (int32_t i=0;i<n;i++) {
        key[i]=cars[i].ended ? cars[i].place : cars[i].position+7;
        slot[i]=i;
    }
    bool swapped;
    do {
        swapped=false;
        for (int32_t k=0;k<n-1;k++) {
            if (key[k+1]<key[k]) {
                int32_t t=key[k+1]; key[k+1]=key[k]; key[k]=t;
                t=slot[k+1]; slot[k+1]=slot[k]; slot[k]=t;
                swapped=true;
            }
        }
    } while (swapped);
    for (int32_t i=0;i<n;i++) {
        int32_t v=key[i]>6 ? key[i]-6 : key[i];
        cars[slot[i]].place=v;
        byPlace[i]=slot[i];
        s->place[c][slot[i]]=v;
    }
}

void evrStageBegin(EvrStage *stage, uint8_t mode)
{
    stage->mode=mode;
    if (mode==M_CHALLENGE) stage->time18=25;   /* MaxOvertake default */
}

void evrStageKey(EvrStage *stage, int key, int32_t value)
{
    switch (key) {
    case EVR_KEY_TIME:
        stage->time14=value;
        if (stage->mode!=M_CHALLENGE) stage->time18=value;
        break;
    case EVR_KEY_POINTS: stage->time14=value; break;
    case EVR_KEY_MAXOVERTAKE: if (stage->mode==M_CHALLENGE) stage->time18=value; break;
    default: break;
    }
}

int32_t evrStageSetupSlow(uint8_t mode, int32_t helperMs, int32_t time14)
{
    if (mode==M_TIMED_RUN) return helperMs/1000*1000;
    if (mode==M_HOTLAP) return helperMs/100*100;
    return time14;
}

/* ---- E10 additions: CAR CHALLENGE (mode 8) ---- */

void evrWriteCarChallenge(EventResultState *s, EvrCarChallenge *c, int32_t challengeCar)
{
    if (!(c->distance==0.0f)) {
        volatile float total=c->distanceTotal+c->distance;
        c->distanceTotal=total;
    }
    if (s->lapBest>evrRequested(s)) { c->garageSlot=-1; return; }
    c->carsEarned=(int32_t)((uint32_t)c->carsEarned+1u);
    c->recordCar=(uint8_t)challengeCar;
    s->record.flags|=8;
    c->stagedOccupied=1;
    c->carEarned=1;
}

void evrCarChallengeResults(EventResultState *s, EvrCarChallenge *c, int32_t challengeCar)
{
    c->recordCar=(uint8_t)(c->hiredCar<0 ? (uint32_t)c->garageSlot|0x80u : (uint32_t)c->hiredCar);
    if (c->hiredCar<0) {
        if (s->completed) {
            s->record.flags|=4;
            evrWriteCarChallenge(s,c,challengeCar);
        } else c->garageSlot=-1;
    } else {
        if (s->completed) s->record.flags|=4;
        c->hiredCar=-1;
    }
    if (!(s->record.flags&4)) {
        s->circuitIndex=(int32_t)s->stage.circuits+1;
        c->abortFlag=1;
    } else if (s->record.flags&8) c->passFlag=1;
    c->resultsDone=1;
}

void evrTimeAttackResults(EventResultState *s, EvrTimeAttack *t)
{
    s->record.flags|=4;                              /* mode 2: 0x8c0c3604 */
    t->bestLapStored=t->distanceStored=false;
    if (t->hiredCar<0) {
        t->bestLapStored=true;                       /* 0x8c0c2d48 for every run */
        if (s->completed) s->record.flags|=4;
        {                                            /* 0x8c0557a0 */
            volatile float value=t->lastLap==0.0f ? t->driven : t->lastLap;
            volatile float delta=value-t->odometer;
            volatile float total=t->distanceTotal+delta;
            t->odometer=value;
            t->distanceTotal=total;
            t->distanceStored=true;
        }
    } else {
        if (s->completed) {
            s->record.flags|=4;
            t->bestLapStored=true;
        }
        t->hiredCar=-1;
    }
    t->unlockPass=false;
    t->newBestShown=0;
    t->abortFlag=0;
    if (!(s->record.flags&4)) {
        s->circuitIndex=1+(int32_t)s->stage.circuits;
        t->abortFlag=1;
    } else if (s->record.flags&8) t->newBestShown=1;
    if (s->record.flags&8) t->unlockPass=true;
}

/* E30: the mileage word D+0x30 (qa/evidence/E30-time-attack-mileage.md; tools/check_ta_mileage.py). */
float evrMileageStart(int32_t eventCar, int32_t stageMode, float garageOdometer, float stagedMileage)
{
    /* race setup 0x8c01c272: garage record +0x24 only when no fixed car (0x8c186100 < 0) and the mode is not 8 */
    if (eventCar<0 && stageMode!=8) return garageOdometer;
    return stagedMileage;
}
