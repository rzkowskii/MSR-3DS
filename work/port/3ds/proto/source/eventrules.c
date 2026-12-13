#include "eventrules.h"
#include <math.h>
#include <string.h>

/* Kudos constants, 0x8c112b70 (retail floats). Index = byte offset / 4. */
static const float K[] = {
    -50.0f, -25.0f, 50.0f, 50.0f, 10.0f, 50.0f, 50.0f, 50.0f,      /* 0x00..0x1c */
    -0.5f, -10.0f, 1.0f, 1.0f, 10.0f, 20.0f, 0.05f, 5.0f,          /* 0x20..0x3c */
    2.5f, 500.0f, 0.7f, 2.0f, 100.0f, 0.4f, 1.0f, 2.0f,            /* 0x40..0x5c */
    1.0f, 0.5f, 0.5f, 0.1f, 0.2f, 0.2f, 0.5f, 0.4f,                /* 0x60..0x7c */
    1.0f, 1.0f, 1.0f, 1.0f, -60.0f, 60.0f                          /* 0x80..0x94 */
};
#define KO(offset) K[(offset)/4]

/* Every failure path in the arithmetic poisons with NaN; the public entry
 * rejects non-finite results instead of reproducing SH-4 ftrc saturation. */
static float tenth(float value)
{
    volatile float scaled=value*10.0f;
    if (!isfinite(scaled) || scaled < -2147483648.0f || scaled >= 2147483648.0f) return NAN;
    volatile float whole=(float)(int32_t)scaled;
    return whole/10.0f;
}

/* SH-4 fmac as executed by the reference: product rounded, then the add. */
static float mac(float sum,float a,float b)
{
    volatile float product=a*b;
    return sum+product;
}

/* 0x8c05b7da chapter factor: 1 + (2-1)*(chapter-1)/chapterCount. */
static float chapterFactor(const EventRulesContext *c)
{
    volatile float span=KO(0x5c)-KO(0x58);
    volatile float t=(float)(c->chapter-1)*span;
    t=t/(float)c->chapterCount;
    return KO(0x58)+t;
}

/* 0x8c05b970 time ratio (shared by HOTLAP, TIMED RUN and CHALLENGE LAP). */
static float ratio(const EventRulesContext *c,float time)
{
    volatile float target=(float)c->targetMs;
    volatile float adjustment=target*c->timeAdjustment;
    adjustment*=c->playerScale-1.0f;
    volatile float fast=target-adjustment;
    float value;
    if (time>fast) {
        volatile float slow=(float)c->slowMs;
        volatile float num=slow-time, den=slow-fast;
        value=num/den;
    } else {
        volatile float gap=(fast-time)/1000.0f;
        volatile float scale=c->playerScale/mac(1.0f,4.0f,(float)c->chapter*c->chapterAdjustment);
        volatile float cap=5.0f*scale;
        volatile float minutes=target/(60.0f*1000.0f);
        cap*=minutes;
        if (gap>cap) gap=cap;
        value=mac(1.0f,1.0f,gap/cap);
    }
    return tenth(value);
}

/* 0x8c05b6ec average opponent car Scale; 0 (after an error print) if none. */
static float averageOpponentScale(const EventRulesContext *c)
{
    volatile float sum=0.0f;
    for (int i=0;i<c->opponentCount;i++) sum=sum+c->opponentScale[i];
    if (!c->opponentCount) return 0.0f;
    return sum/(float)c->opponentCount;
}

float eventRulesHandicap(const EventRulesContext *c)
{
    volatile float d=averageOpponentScale(c)-c->playerScale;
    volatile float x=d/4.0f;
    if (x>0.0f) x=x*x; else { volatile float sq=x*x; x=-sq; }
    volatile float y=x+1.0f;
    return y/2.0f;
}

static int32_t circuitLapSum(const EventRulesContext *c)
{
    uint32_t sum=0;
    for (int i=0;i<c->circuitCount;i++) sum+=(uint32_t)c->circuitLaps[i];
    return (int32_t)sum;
}

static float scaledStep(int32_t n,int32_t cap,float lo,float hi,float div)
{
    if (n>cap) n=cap;
    n-=1;
    volatile float t=hi-lo;
    t=t*(float)n;
    t=t/div;
    return lo+t;
}

float eventRulesModeFactor(const EventRulesContext *c)
{
    float f=1.0f;
    int32_t laps=circuitLapSum(c);
    switch (c->mode) {
    case EVENT_HOTLAP: f=c->subtype==1?KO(0x68):KO(0x64); break;
    case EVENT_TIMED_RUN:
        f=scaledStep((int32_t)((uint32_t)c->circuitCount*(uint32_t)laps),15,KO(0x74),KO(0x78),14.0f); break;
    case EVENT_ONE_ON_ONE:
        f=scaledStep((int32_t)((uint32_t)c->circuitCount*(uint32_t)laps),10,KO(0x6c),KO(0x70),9.0f); break;
    case EVENT_STREET_RACE:
        f=scaledStep((int32_t)((uint32_t)c->opponentCount*(uint32_t)laps),12,KO(0x7c),KO(0x80),11.0f); break;
    default: break;
    }
    return mac(1.0f,KO(0x60),f);
}

/* 0x8c05bacc HOTLAP (also CHALLENGE LAP) and 0x8c05ba18 TIMED RUN. */
static float timeBase(const EventRulesContext *c,const EventRulesRecord *r,bool timedRun)
{
    int32_t target=(int32_t)r->field2*100;
    float first=timedRun?(float)(int32_t)((uint32_t)target-(uint32_t)r->value4):(float)r->value4;
    volatile float sum=KO(0x18)*ratio(c,first);
    return tenth(mac(sum,ratio(c,(float)target),KO(0x1c)));
}

/* 0x8c05bece ONE ON ONE: signed sqrt of the margin in minutes-units. */
static float oneOnOneBase(const EventRulesContext *c,const EventRulesRecord *r)
{
    volatile float x=(float)r->field2/KO(0x94);
    volatile float h2=eventRulesHandicap(c)*2.0f;
    if (x!=0.0f) {
        if (x>0.0f) x=sqrtf(x);
        else { volatile float n=-x; n=sqrtf(n); x=-n; }
    }
    volatile float s=x+1.0f;
    volatile float base=KO(0x14)*s;
    return tenth(base*h2);
}

/* 0x8c05bda4 (single circuit) and 0x8c05bdf0 (several circuits). */
static float placeTerm(const EventRulesContext *c,float v)
{
    volatile float h=eventRulesHandicap(c);
    if (c->circuitCount>1) {
        volatile float total=(float)(int32_t)((uint32_t)c->circuitCount*(uint32_t)c->pointsPerCircuit);
        volatile float slow=(float)c->slowMs;
        volatile float t=0.0f;
        if (total!=slow) { volatile float num=v-slow, den=total-slow; t=num/den; }
        return tenth(h*t);
    }
    volatile float h2=h*2.0f;
    volatile float n=(float)c->opponentCount;
    volatile float t=(n-v)/n;
    return tenth(t*h2);
}

static float streetBase(const EventRulesContext *c,const EventRulesRecord *r)
{
    float weight=c->circuitCount>1?KO(0x0c):KO(0x08);
    volatile float sum=weight*placeTerm(c,(float)r->value4);
    return tenth(mac(sum,placeTerm(c,(float)r->field2),weight));
}

/* Shared car-Scale weight of 0x8c05bb52/0x8c05bc98:
 * k = 0.4 + 0.6*(1 - (S-1)/4), the 0.6 formed as -0.4+1 and applied by fmac. */
static float challengeWeight(const EventRulesContext *c)
{
    volatile float s=c->playerScale+(-1.0f);
    s=s/4.0f;
    volatile float rest=1.0f-s;
    volatile float share=(-KO(0x54))+1.0f;
    return mac(KO(0x54),share,rest);
}

/* 0x8c05bb52 speed term: v clamped to [0.7 Sp, 2 Sp] (low test first),
 * tenth((((v-lo)/(hi-lo))^2 * k) * 100). */
static float speedTerm(const EventRulesContext *c,float v)
{
    volatile float lo=c->challengeParam*KO(0x48);
    volatile float hi=c->challengeParam*KO(0x4c);
    volatile float k=challengeWeight(c);
    if (lo>v) v=lo;
    if (v>hi) v=hi;
    volatile float span=hi-lo;
    volatile float t=v-lo;
    t=t/span;
    t=t*t;
    t=t*k;
    t=t*KO(0x50);
    return tenth(t);
}

/* 0x8c05bbec: bit 31 of value4 and bit 15 of field2 mark MPH values, scaled
 * by the literal 1.6093 at 0x8c05bc34 (not 1.609344). */
static float speedBase(const EventRulesContext *c,const EventRulesRecord *r)
{
    volatile float first,second;
    if ((uint32_t)r->value4&0x80000000u) {
        first=(float)(int32_t)((uint32_t)r->value4&0x7fffffffu);
        first=first*1.6093000173568726f;
    } else first=(float)r->value4;
    if ((uint16_t)r->field2&0x8000u) {
        second=(float)(int32_t)((uint16_t)r->field2&0x7fffu);
        second=second*1.6093000173568726f;
    } else second=(float)r->field2;
    volatile float sum=speedTerm(c,first);
    sum=sum+speedTerm(c,second);
    return tenth(sum);
}

/* 0x8c05bc98 overtake term: Max = +0x18 as an int, lo = 0.7*O (literal
 * 0x8c05bd90), v clamped to [lo, Max]; tenth((((v-lo)/(Max-lo))^2*k)*500). */
static float overtakeTerm(const EventRulesContext *c,float v)
{
    volatile float max=(float)c->targetMs;
    volatile float lo=c->challengeParam*0.699999988079071f;
    volatile float k=challengeWeight(c);
    if (lo>v) v=lo;
    if (v>max) v=max;
    volatile float span=max-lo;
    volatile float t=v-lo;
    t=t/span;
    t=t*t;
    t=t*k;
    t=t*KO(0x44);
    return tenth(t);
}

/* 0x8c05bd34 OVERTAKE: tenth(term(value4) + term(field2)). */
static float overtakeBase(const EventRulesContext *c,const EventRulesRecord *r)
{
    volatile float sum=overtakeTerm(c,(float)r->value4);
    sum=sum+overtakeTerm(c,(float)r->field2);
    return tenth(sum);
}

float eventRulesBase(const EventRulesContext *c,const EventRulesRecord *r)
{
    if (c->mode==EVENT_TIME_ATTACK || c->mode==EVENT_CAR_CHALLENGE) return 0.0f;
    volatile float base=0.0f;
    if (r->flags&2) {
        if (!(r->flags&4) || !(r->flags&8)) return 0.0f;
        switch (c->mode) {
        case EVENT_HOTLAP: base=timeBase(c,r,false); break;
        case EVENT_TIMED_RUN: base=timeBase(c,r,true); break;
        case EVENT_STREET_RACE: base=streetBase(c,r); break;
        case EVENT_ONE_ON_ONE: base=oneOnOneBase(c,r); break;
        case EVENT_CHALLENGE:
            if (c->subtype==CHALLENGE_LAP) base=timeBase(c,r,false);
            else if (c->subtype>=5 && c->subtype<=7) base=speedBase(c,r);
            else if (c->subtype==CHALLENGE_OVERTAKE) base=overtakeBase(c,r);
            break;
        default: break;
        }
    }
    base=base*eventRulesModeFactor(c);
    base=base*chapterFactor(c);
    base=base*KO(0x84);
    return tenth(base);
}

float eventRulesStyle(const EventRulesContext *c,const EventRulesRecord *r)
{
    volatile float style=mac(0.0f,(float)r->styleSixBits,KO(0x28));
    style=mac(style,(float)r->styleTenBits,KO(0x2c));
    style=style*c->playerScale;
    style=style*chapterFactor(c);
    style=style*KO(0x88);
    return tenth(style);
}

float eventRulesPenalty(const EventRulesContext *c,const EventRulesRecord *r)
{
    volatile float p;
    if (!r->penaltyA && !r->penaltyB) {
        p=(c->mode==EVENT_STREET_RACE || c->mode==EVENT_ONE_ON_ONE)?KO(0x34):KO(0x30);
        p=p*c->playerScale;
    } else {
        p=(float)r->penaltyB*KO(0x20);
        p=mac(p,KO(0x24),(float)r->penaltyA);
        if (c->mode==EVENT_CHALLENGE)
            p=p*((c->subtype>=5 && c->subtype<=7)?KO(0x3c):KO(0x40));
        p=p*c->playerScale;
    }
    p=p*chapterFactor(c);
    p=p*KO(0x8c);
    return tenth(p);
}

static bool valid(const EventRulesContext *c,const EventRulesRecord *r)
{
    if (!c || !r || c->mode>8 || c->opponentCount>EVENTRULES_MAX_OPPONENTS ||
        c->circuitCount>EVENTRULES_MAX_CIRCUITS || c->chapterCount<=0 || c->chapterCount>127 ||
        c->chapter< -1 || c->chapter>127 || !isfinite(c->playerScale) ||
        !isfinite(c->timeAdjustment) || !isfinite(c->chapterAdjustment) || !isfinite(c->challengeParam) ||
        r->styleTenBits>1023 || r->styleSixBits>63) return false;
    for (int i=0;i<c->opponentCount;i++) if (!isfinite(c->opponentScale[i])) return false;
    return true;
}

bool eventRulesScore(const EventRulesContext *c,const EventRulesRecord *r,EventRulesScore *out)
{
    if (!out || !valid(c,r)) return false;
    EventRulesScore s;
    memset(&s,0,sizeof s);
    s.handicap=eventRulesHandicap(c);
    s.modeFactor=eventRulesModeFactor(c);
    if (c->chapter==-1 || c->mode==EVENT_TIME_ATTACK || c->mode==EVENT_CAR_CHALLENGE) {
        s.outcome=EVENTRULES_UNSCORED; *out=s; return true;
    }
    volatile float total=0.0f;
    if (!(r->flags&2)) s.outcome=EVENTRULES_UNATTEMPTED;
    else if (!(r->flags&4)) { total=KO(0x00); s.outcome=EVENTRULES_ABORTED; }
    else if (!(r->flags&8)) { total=KO(0x04); s.outcome=EVENTRULES_FAILED; }
    else if (c->mode==EVENT_HEAD_TO_HEAD || c->mode==EVENT_CHAMPIONSHIP) s.outcome=EVENTRULES_UNSCORED;
    else {
        s.outcome=EVENTRULES_PASSED;
        s.event=eventRulesBase(c,r);
        s.style=eventRulesStyle(c,r);
        s.penalty=eventRulesPenalty(c,r);
        total=total+s.event;
        total=total+s.style;
        total=total+s.penalty;
    }
    if (r->flags&16) total=total*2.0f;
    s.total=tenth(total);
    if (!isfinite(s.total) || !isfinite(s.event) || !isfinite(s.style) || !isfinite(s.penalty)) return false;
    long long t=llroundf(s.total*10.0f);
    if (t<INT32_MIN || t>INT32_MAX) return false;
    s.tenths=(int32_t)t;
    *out=s;
    return true;
}
