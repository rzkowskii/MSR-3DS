#include "challenge_rules.h"
#include <math.h>
#include <stddef.h>

/* Type numbers of G+0xe0 (qa/EVENT-RULES.md section 1). */
enum { MODE_CHALLENGE=6, MODE_CAR_CHALLENGE=8 };
enum { TYPE_STOPZONE=3, TYPE_STOPZONE_CONES=4, TYPE_TOPSPEED=5, TYPE_TOPSPLIT=6,
       TYPE_AVERAGESPLIT=7, TYPE_OVERTAKE=9, TYPE_LAP=10 };

/* km/h per mph as the original holds it: 0x3fcdfd8b (1.6093f). */
static float mphDivisor(void)
{
    union { uint32_t u; float f; } k={0x3fcdfd8bu};
    return k.f;
}

/* The target 0x8c113b7c is an integer in the units on screen. */
static bool targetMissed(const EventResultState *s, float kmh)
{
    volatile float v=kmh;
    if (s->mph) v=v/mphDivisor();
    volatile float want=(float)s->reqChallenge;
    return want>v;
}

void challengeReset(EventResultState *s, ChallengeState *c)
{
    s->topSpeed=0.0f;
    s->speedSum=0.0f;
    s->challengeCount=0;
    s->clockBonus=0;
    for (int i=0;i<CHALLENGE_CARS;i++) { c->gap[i]=0.0f; c->prevGap[i]=0.0f; }
}

float challengeSpeedKmh(float velX, float velZ, float rate)
{
    /* 0x8c0aa0e8: length of (x,0,z), exactly 0 when both are 0. */
    float len=0.0f;
    if (!(velX==0.0f && velZ==0.0f)) {
        volatile float xx=velX*velX, zz=velZ*velZ;
        volatile float sum=xx+zz;
        len=sqrtf(sum);
    }
    volatile float perHour=rate*3600.0f;
    volatile float k=1000.0f/perHour;
    volatile float v=len/k;
    return v;
}

static void topSpeed(EventResultState *s, const ChallengeTickInput *in)
{
    if (s->raceRunning && s->timeoutStamp==0.0f) {
        float v=challengeSpeedKmh(in->velX,in->velZ,s->frameRate);
        if (v>s->topSpeed) s->topSpeed=v;
    }
    if (!s->timedOut) return;
    if (targetMissed(s,s->topSpeed)) s->failFlag=1;
    else s->completed=1;
}

static void overtakes(EventResultState *s, ChallengeState *c, const ChallengeTickInput *in)
{
    if (s->raceRunning && s->timeoutStamp==0.0f) {
        int32_t n=s->carCount;
        if (n>CHALLENGE_CARS) n=CHALLENGE_CARS;
        volatile float length=in->trackLength;
        volatile float half=length*0.5f;
        volatile float quarter=length*0.25f;
        for (int32_t i=0;i<n;i++) {
            volatile float gap=in->routeDistance[i]-in->routeDistance[0];
            if (gap>half) gap=gap-length;
            if (-half>gap) gap=gap+length;
            float prev=c->prevGap[i];
            if (0.0f>gap && prev>0.0f) {         /* a car ahead is now behind */
                if (quarter>prev) s->challengeCount++;
            } else if (gap>0.0f && 0.0f>prev) {  /* a car behind is now ahead */
                if (quarter>gap) s->challengeCount--;
            }
            c->gap[i]=gap;
            c->prevGap[i]=gap;
        }
    }
    if (!s->timedOut) return;
    if (s->challengeCount>=s->reqChallenge) s->completed=1;
    else s->failFlag=1;
}

static void lapping(EventResultState *s, ChallengeState *c, const ChallengeTickInput *in)
{
    if (s->timeoutStamp==0.0f) {
        for (int i=0;i<2;i++) {
            volatile float laps=(float)in->lap[i];
            volatile float whole=in->trackLength*laps;
            volatile float p=0.0f+whole;
            p=p+in->routeDistance[i];
            c->gap[i]=p;
        }
        volatile float lead=c->gap[0]-c->gap[1];
        if (lead>in->trackLength) {
            if (s->challengeCount==0)
                s->challengeCount=(int32_t)((uint32_t)s->globalMs-(uint32_t)in->playerFirstCrossMs);
        } else {
            s->challengeCount=0;
        }
    }
    if (!s->timedOut) return;
    if (s->challengeCount!=0) s->completed=1;
    else s->failFlag=1;
}

void challengeTick(EventResultState *s, ChallengeState *c, const ChallengeTickInput *in)
{
    if (in->halted || s->mode!=MODE_CHALLENGE) return;
    switch (s->subtype) {
    case TYPE_TOPSPEED:
        topSpeed(s,in);
        break;
    case TYPE_TOPSPLIT:
        if (s->timeoutStamp!=0.0f && targetMissed(s,s->topSpeed)) s->failFlag=1;
        break;
    case TYPE_AVERAGESPLIT:
        if (s->timeoutStamp!=0.0f) {
            volatile float n=(float)(int32_t)((uint32_t)s->splitCount*3u);
            volatile float average=s->speedSum/n;
            if (targetMissed(s,average)) s->failFlag=1;
        }
        break;
    case TYPE_OVERTAKE:
        overtakes(s,c,in);
        break;
    case TYPE_LAP:
        lapping(s,c,in);
        break;
    default:
        break;
    }
    /* Every Type: too much contact damage fails the challenge. */
    if (in->failDamage!=0 && in->penaltyB>=in->failDamage) s->failFlag=1;
}

void challengeCrossSample(EventResultState *s, float velX, float velZ, int16_t lap, int16_t sector)
{
    if (s->mode!=MODE_CHALLENGE && s->mode!=MODE_CAR_CHALLENGE) return;
    float v=challengeSpeedKmh(velX,velZ,s->frameRate);
    if (lap!=0 || sector!=0) {
        volatile float sum=s->speedSum+v;
        s->speedSum=sum;
    }
    if (v>s->topSpeed) s->topSpeed=v;
}

bool challengeStopZoneHit(const ChallengeStopZone *z, float posX, float posZ, float velX, float velZ)
{
    volatile float dz=z->bz-z->az, dx=z->bx-z->ax;
    volatile float rz=posZ-z->az, rx=posX-z->ax;
    volatile float zz=dz*dz, xx=dx*dx, len2=zz+xx;
    volatile float tz=dz*rz, tx=dx*rx, along=tz+tx;
    if (along>len2 || 0.0f>along) return false;
    volatile float root=sqrtf(len2);
    volatile float inv=1.0f/root;
    volatile float ux=dx*inv, uz=dz*inv;
    volatile float a=-ux*rz;
    volatile float b=rx*uz;
    volatile float across=a+b;
    if (across>z->halfWidth || -z->halfWidth>across) return false;
    volatile float vz2=velZ*velZ, vx2=velX*velX, sum=vz2+vx2;
    volatile float speed=sqrtf(sum);
    return !(speed>0.05f);
}

void challengeStopZoneTick(ChallengeState *c, const ChallengeStopZone *zones,
                           float posX, float posZ, float velX, float velZ)
{
    if (c->zoneCount==0 || c->zoneNext>=c->zoneCount) return;
    if (!challengeStopZoneHit(&zones[c->zoneNext],posX,posZ,velX,velZ)) return;
    c->zoneNext++;
    if (c->zoneNext==c->zoneCount) c->zonesDone=1;
}

void challengeLapEnd(EventResultState *s, ChallengeState *c)
{
    if (s->mode!=MODE_CHALLENGE) return;
    if (s->subtype!=TYPE_STOPZONE && s->subtype!=TYPE_STOPZONE_CONES) return;
    if (!c->zonesDone) s->failFlag=1;
    c->zoneNext=0;
    c->zonesDone=0;
}

const char *challengeBlocker(int32_t type)
{
    switch (type) {
    case TYPE_TOPSPEED: case TYPE_TOPSPLIT: case TYPE_AVERAGESPLIT:
    case TYPE_OVERTAKE: case TYPE_LAP:
        return NULL;
    case 1: return "CONE challenge: unused by the retail game (no result rule, no cones on the disc)";
    case 2: return "DISTANCE challenge: unused by the retail game (no live rule, no result)";
    case 3: return "STOPZONE challenge: unused by the retail game (no zones on the disc, no result)";
    case 4: return "STOPZONE_CONES challenge: unused by the retail game (no zones or cones on the disc)";
    case 8: return "MINSPEED challenge: unused by the retail game (no live rule, no result)";
    default: return "CHALLENGE type unknown to the retail game";
    }
}
