#include "kudos.h"
#include <math.h>
#include <string.h>

static float tenth(float value)
{
    float scaled=value*10.0f;
    if (!isfinite(scaled) || scaled < -2147483648.0f || scaled >= 2147483648.0f) return NAN;
    return (float)(int32_t)scaled/10.0f;
}

static float addProduct(float sum,float a,float b)
{
    volatile float product=a*b;
    return sum+product;
}

/* 0x8c05b970. Preserve the original branch, cap and operation order. */
static float ratio(const KudosContext *c,float time)
{
    float target=(float)c->targetMs;
    float adjustment=target*c->timeAdjustment;
    adjustment*=c->carScale-1.0f;
    float fast=target-adjustment;
    float value;
    if (time>fast) {
        value=((float)c->slowMs-time)/((float)c->slowMs-fast);
    } else {
        float gap=(fast-time)/1000.0f;
        float scale=c->carScale/addProduct(1.0f,4.0f,(float)c->chapter*c->chapterAdjustment);
        float cap=5.0f*scale;
        cap*=target/(60.0f*1000.0f);
        if (gap>cap) gap=cap;
        value=addProduct(1.0f,1.0f,gap/cap);
    }
    return tenth(value);
}

bool kudosHotlap(const KudosContext *c,const KudosRecord *r,KudosScore *out)
{
    if (!c || !r || !out || c->targetMs<=0 || c->slowMs<=0 || c->targetMs>=36000000 ||
        c->slowMs>=36000000 || c->chapterCount<=0 || c->chapterCount>127 ||
        c->chapter < -1 || c->chapter>127 || !isfinite(c->carScale) || c->carScale<0.1f || c->carScale>16 ||
        !isfinite(c->timeAdjustment) || c->timeAdjustment<0 || c->timeAdjustment>0.25f ||
        !isfinite(c->chapterAdjustment) || c->chapterAdjustment<0 || c->chapterAdjustment>1 ||
        r->timeMs<0 || r->timeMs>36000000 ||
        r->styleTenBits>1023 || r->styleSixBits>63) return false;
    float fast=(float)c->targetMs-((float)c->targetMs*c->timeAdjustment)*(c->carScale-1.0f);
    if (fast<=0 || (float)c->slowMs==fast) return false;
    KudosScore score={0};
    if (c->chapter==-1 || !(r->flags&2)) { *out=score;return true; }
    if (!(r->flags&4)) {score.total=-50;score.outcome=KUDOS_ABORTED;}
    else if (!(r->flags&8)) {score.total=-25;score.outcome=KUDOS_FAILED;}
    else {
        score.outcome=KUDOS_PASSED;
        float chapter=1.0f+(float)(c->chapter-1)/(float)c->chapterCount;
        float base=50.0f*ratio(c,(float)r->timeMs);
        base=addProduct(base,50.0f,ratio(c,(float)(r->requestedTargetHundreds*100)));
        base=tenth(base);
        /* 0x8c05b830 gives FASTEST and AVERAGE distinct entries, both 0.5. */
        score.event=tenth((base*1.5f)*chapter);
        float style=addProduct(0.0f,(float)r->styleSixBits,1.0f);
        style=addProduct(style,(float)r->styleTenBits,1.0f);
        score.style=tenth((style*c->carScale)*chapter);
        float penalty;
        if (!r->penaltyA && !r->penaltyB) penalty=10.0f*c->carScale;
        else penalty=addProduct((float)r->penaltyB*-0.5f,-10.0f,(float)r->penaltyA)*c->carScale;
        score.penalty=tenth(penalty*chapter);
        score.total=(score.event+score.style)+score.penalty;
    }
    if (r->flags&16) score.total*=2.0f;
    score.total=tenth(score.total);
    if (!isfinite(score.total)) return false;
    /* total is already a decimal tenth; round back to its exact integer
     * representation instead of truncating binary floating error twice. */
    long long tenths=llroundf(score.total*10.0f);
    if (tenths<INT32_MIN || tenths>INT32_MAX) return false;
    score.tenths=(int32_t)tenths;
    *out=score;
    return true;
}
