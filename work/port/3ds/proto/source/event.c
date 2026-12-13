#if !defined(__3DS__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#include "event.h"
#include "asset_hash.h"
#include "asset_packet_read.h"
#include "eventrules.h"
#include "race_clock.h"
#include "portmath.h"
#include <math.h>
#include <string.h>

static uint32_t word(const unsigned char *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24;
}

static float number(const unsigned char *p)
{
    uint32_t bits=word(p);
    float result;
    memcpy(&result,&bits,4);
    return result;
}

static bool point(GatePoint *p, const unsigned char *bytes)
{
    *p=(GatePoint){number(bytes),number(bytes+4),number(bytes+8)};
    return isfinite(p->x) && isfinite(p->y) && isfinite(p->z) &&
           fabsf(p->x)<8192 && fabsf(p->y)<8192 && fabsf(p->z)<8192;
}

EventSpawnBlock eventSpawnBlock(unsigned mode, bool hasRaceStart, bool spawnOverride)
{
    /* 0x8c0c86c4: with base+0x2ee0 set, RaceStartPos when registered; else
     * HOTLAP (0) and TIMEATTACK (2) always take StartPos and every other
     * mode takes RaceStartPos when registered. */
    if (!spawnOverride && (mode==0 || mode==2)) return EVENT_SPAWN_STARTPOS;
    return hasRaceStart ? EVENT_SPAWN_RACESTARTPOS : EVENT_SPAWN_STARTPOS;
}

static bool segment(GatePoint *pair, const unsigned char *bytes)
{
    if (!point(&pair[0],bytes) || !point(&pair[1],bytes+12)) return false;
    float dx=pair[0].x-pair[1].x,dz=pair[0].z-pair[1].z;
    return dx*dx+dz*dz>=0.0001f;
}

static void selectSpawn(EventConfig *config, EventSetup *setup)
{
    setup->spawnBlock=eventSpawnBlock(setup->mode,(setup->flags&EVENT_SETUP_HAS_RACESTART)!=0,
                                     (setup->flags&EVENT_SETUP_SPAWN_OVERRIDE)!=0);
    const GatePoint *block=setup->spawnBlock==EVENT_SPAWN_RACESTARTPOS ? setup->raceStartPos : setup->startPos;
    config->spawn=block[0];
    config->headingPoint=block[1];
}

static AssetPacketStatus loadSetup(EventConfig *config, EventSetup *setup, const char *path,
                                   const char *routePath, const uint32_t *routeHash, uint32_t *packetHash)
{
    unsigned char data[EVENT_PACKET_V2];
    size_t size=0;
    bool bound=routePath || routeHash;
    AssetPacketStatus status=assetPacketRead(path,bound ? data : NULL,sizeof data,&size);
    if (status!=ASSET_PACKET_READY) return status;
    if (!bound || (size!=EVENT_PACKET_V1 && size!=EVENT_PACKET_V2) || memcmp(data,"MSRE",4))
        return ASSET_PACKET_INVALID;
    uint32_t version=word(data+4);
    if (!((size==EVENT_PACKET_V1 && version==1) || (size==EVENT_PACKET_V2 && version==2))) return ASSET_PACKET_INVALID;
    EventConfig candidate={.laps=word(data+8),.targetMs=word(data+12),
        .countdownMs=word(data+16),.refresh=number(data+20),.blanks=word(data+24),.routeHash=word(data+28)};
    EventSetup s={.version=(uint8_t)version,.circuitCount=1,.chapter=-1,.raceIndex=-1};
    if (version==2) {
        s.mode=data[128];s.subtype=data[129];s.circuitIndex=data[130];s.circuitCount=data[131];
        s.rain=data[132];s.fog=data[133];s.failDamage=data[134];
        s.chapter=(int32_t)word(data+136);s.raceIndex=(int32_t)word(data+140);
        s.slowMs=(int32_t)word(data+144);s.param=number(data+148);
        s.maxOvertake=(int32_t)word(data+152);s.requested=(int32_t)word(data+156);
        s.opponentCount=word(data+160);s.flags=word(data+164);
        if (s.mode>8 || s.subtype>10 || data[135] || !s.circuitCount || s.circuitCount>EVENT_MAX_CIRCUITS ||
            s.circuitIndex>=s.circuitCount || s.chapter<-1 || s.chapter>255 || s.raceIndex<-1 ||
            s.slowMs<0 || s.slowMs>=EVENT_NO_TIME || !isfinite(s.param) ||
            s.opponentCount>EVENT_MAX_OPPONENTS || (s.flags&~EVENT_SETUP_FLAGS)) return ASSET_PACKET_INVALID;
        if (s.flags&EVENT_SETUP_HAS_RACESTART) {
            if (!segment(s.raceStartPos,data+168)) return ASSET_PACKET_INVALID;
        } else {
            static const unsigned char zero[24];
            if (memcmp(data+168,zero,sizeof zero)) return ASSET_PACKET_INVALID;
        }
    }
    /* v1 rules unchanged. v2 also admits zero laps for TIME ATTACK, a timed
     * CHALLENGE and CAR CHALLENGE (no Laps key = no lap limit, 0x8c07e428).
     * Several v2 modes have no Time field. */
    bool timeOptional=version==2 && (s.mode==2 || s.mode==3 || s.mode==5 || s.mode==7);
    bool lapsOptional=version==2 && (s.mode==EVENT_TIME_ATTACK ||
        ((s.mode==EVENT_CHALLENGE || s.mode==EVENT_CAR_CHALLENGE) && candidate.targetMs));
    if ((!candidate.laps && !lapsOptional) || candidate.laps>EVENT_MAX_LAPS ||
        (!candidate.targetMs && !timeOptional) ||
        candidate.targetMs>=EVENT_NO_TIME || candidate.countdownMs>10000 ||
        !isfinite(candidate.refresh) || candidate.refresh<20 || candidate.refresh>120 ||
        !candidate.blanks || candidate.blanks>4) return ASSET_PACKET_INVALID;
    if (!segment(s.startPos,data+32)) return ASSET_PACKET_INVALID;
    for (unsigned i=0;i<3;i++)
        if (!segment(candidate.gates[i],data+56+i*24)) return ASSET_PACKET_INVALID;
    /* The original's start is 4.0 s for every race kind (setup preset 0x8c01c0b4, round start 0x8c01b74c;
     * GO at stamp + 4.0, literal 0x8c0742fc). Packs built before 8 Dec 2026 carry 3000, so the packet's
     * value only says whether there is a countdown at all (0: test fixtures). */
    if (candidate.countdownMs) candidate.countdownMs=(uint32_t)(RACE_START_DEFAULT_DELAY*1000.0f);
    selectSpawn(&candidate,&s);
    if (routeHash ? *routeHash!=candidate.routeHash :
                    !assetFileMatches(routePath,ASSET_ROUTE_MAX_BYTES,candidate.routeHash)) return ASSET_PACKET_INVALID;
    *config=candidate;
    if (setup) *setup=s;
    if (packetHash) *packetHash=assetFnv32(ASSET_FNV32_INIT,data,size);
    return ASSET_PACKET_READY;
}

bool eventLoadSetup(EventConfig *config, EventSetup *setup, const char *path, const char *routePath)
{
    return loadSetup(config,setup,path,routePath,NULL,NULL)==ASSET_PACKET_READY;
}

bool eventLoadSetupForRoute(EventConfig *config, EventSetup *setup, const char *path,
                           const RouteFingerprint *fingerprint, uint32_t *packetHash)
{
    return fingerprint && fingerprint->available &&
           eventReadForRoute(config,setup,path,fingerprint,packetHash)==ASSET_PACKET_READY;
}

AssetPacketStatus eventReadForRoute(EventConfig *config, EventSetup *setup, const char *path,
                                   const RouteFingerprint *fingerprint, uint32_t *packetHash)
{
    const uint32_t *routeHash=fingerprint && fingerprint->available ? &fingerprint->hash : NULL;
    return loadSetup(config,setup,path,NULL,routeHash,packetHash);
}

AssetPacketStatus eventReadCourseForRoute(EventConfig *config, EventSetup *setup,
                                         const char *path, const char *legacyPath,
                                         const RouteFingerprint *fingerprint, unsigned mode, unsigned laps,
                                         uint32_t *packetHash, bool *usedLegacy)
{
    if ((mode!=EVENT_TIME_ATTACK && mode!=EVENT_STREET_RACE && mode!=EVENT_ONE_ON_ONE) ||
        (mode==EVENT_TIME_ATTACK ? laps!=0 : !laps || laps>EVENT_MAX_LAPS)) return ASSET_PACKET_INVALID;
    EventConfig candidate;
    EventSetup rules;
    uint32_t hash;
    AssetPacketStatus status=eventReadForRoute(&candidate,&rules,path,fingerprint,&hash);
    bool legacy=status==ASSET_PACKET_MISSING;
    if (legacy)
        status=eventReadForRoute(&candidate,&rules,legacyPath,fingerprint,&hash);
    if (status!=ASSET_PACKET_READY) return status;
    if (!legacy && rules.mode!=EVENT_TIME_ATTACK) return ASSET_PACKET_INVALID;
    candidate.laps=laps;
    candidate.targetMs=0;
    if (mode==EVENT_STREET_RACE || mode==EVENT_ONE_ON_ONE) candidate.countdownMs=4000; /* Standing start, also from a packet without one. */
    rules.mode=(uint8_t)mode;
    rules.subtype=0;
    rules.circuitIndex=0;
    rules.circuitCount=1;
    rules.chapter=rules.raceIndex=-1;
    rules.opponentCount=0;
    selectSpawn(&candidate,&rules);
    *config=candidate;
    *setup=rules;
    if (packetHash) *packetHash=hash;
    if (usedLegacy) *usedLegacy=legacy;
    return ASSET_PACKET_READY;
}

bool eventLoad(EventConfig *config, const char *path, const char *routePath)
{
    return eventLoadSetup(config,NULL,path,routePath);
}

/* Native tick rate 0x8c1bb95c = refresh/blanks (30 in a retail race, qa/TICKRATE.md). */
static float eventTickRate(const EventConfig *config)
{
    return config->refresh/(float)config->blanks;
}

/* Release delay D+0x2c: 4.0 s, or more for the player of a ONE ON ONE head start (event_session.c). */
static float eventDelay(const EventConfig *config)
{
    return (float)config->countdownMs/1000.0f;
}

void eventRestart(RaceEvent *event, const EventConfig *config)
{
    EventConfig copy=*config;
    memset(event,0,sizeof *event);
    event->config=copy;
    event->phase=copy.countdownMs ? EVENT_COUNTDOWN : EVENT_APPROACH;
    event->bestMs=EVENT_NO_TIME;
    event->start.hudState=3;                 /* static 0x8c1145d0 */
    raceStartReset(&event->start,false);     /* no flyby yet: go stamp = mode start */
}

bool eventCanDrive(const RaceEvent *event)
{
    return event->phase==EVENT_APPROACH || event->phase==EVENT_RACING;
}

unsigned eventCountdown(const RaceEvent *event)
{
    if (!event->config.countdownMs) return 0;
    RaceStart copy=event->start;
    RaceStartHud hud=raceStartHud(&copy,0,eventDelay(&event->config),false);
    return hud.digit>0 ? (unsigned)hud.digit : 0;
}

RaceStartHud eventStartHud(RaceEvent *event)
{
    RaceStartHud none={-1,0.0f,0u,false};
    if (!event->config.countdownMs) return none;
    return raceStartHud(&event->start,0,eventDelay(&event->config),false);
}

int eventGateRouteDirection(const GatePoint gate[2], const Route *route, float *station)
{
    if (route->count<2 || !isfinite(route->length) || route->length<=0.0f) return 0;
    int direction=0;
    float walked=0.0f, gateDistance=0.0f;
    for (unsigned i=0;i<route->count;i++) {
        const RoutePoint start=route->points[i], end=route->points[(i+1)%route->count];
        const float segmentStart=walked;
        const float length=pmHypotf(end.x-start.x,end.z-start.z);
        walked+=length;
        const GatePoint previous={.x=start.x,.z=start.z}, current={.x=end.x,.z=end.z};
        const float from=gateSignedSide(&gate[0],&gate[1],&previous);
        float to=gateSignedSide(&gate[0],&gate[1],&current);
        if (!isfinite(from) || !isfinite(to)) return 0;
        /* Count a vertex from its incoming edge, after confirming that the
         * outgoing edge crosses instead of returning to the same side. */
        if (from==0.0f || (from<0.0f && to<0.0f) || (from>0.0f && to>0.0f)) continue;
        GatePoint intersection;
        if (gateIntersect(&gate[0],&gate[1],&previous,&current,&intersection)!=GATE_POINT) continue;
        const double fraction=to==0.0f ? 1.0 : (double)from/((double)from-to);
        if (to==0.0f) {
            const RoutePoint next=route->points[(i+2)%route->count];
            const GatePoint departure={.x=next.x,.z=next.z};
            to=gateSignedSide(&gate[0],&gate[1],&departure);
            if (!isfinite(to) || to==0.0f) return 0;
            if ((from<0.0f)==(to<0.0f)) continue;
        }
        if (direction) return 0; /* Two route branches even if both travel forward. */
        direction=to>0.0f ? 1 : -1;
        gateDistance=(float)(segmentStart+((double)walked-segmentStart)*fraction);
    }
    if (direction) *station=gateDistance<route->length ? gateDistance : 0.0f;
    return direction;
}

GateHit eventGateCrossing(const EventConfig *config, unsigned nextGate, int32_t clock,
                       const GatePoint *previous, const GatePoint *current, int32_t *crossing)
{
    if (nextGate>=3) return GATE_MISS;
    GatePoint intersection={0};
    GateHit hit=gateIntersect(&config->gates[nextGate][0],
                              &config->gates[nextGate][1],previous,current,&intersection);
    if (hit==GATE_MISS) return hit;
    float fraction=0;
    if (hit==GATE_POINT) {
        float dx=current->x-previous->x,dz=current->z-previous->z;
        float length=sqrtf(dx*dx+dz*dz);
        dx=intersection.x-previous->x;dz=intersection.z-previous->z;
        if (length!=0) fraction=sqrtf(dx*dx+dz*dz)/length;
    }
    *crossing=raceClockCrossing(clock,config->refresh,config->blanks,fraction);
    return hit;
}

bool eventGateForwardStep(const EventConfig *config, unsigned gate, int direction, int32_t clock,
                          const GatePoint *previous, const GatePoint *current,
                          EventGateTouch *touch, int32_t *crossing)
{
    if (gate>=3 || !direction) {
        touch->pending=false;
        return false;
    }
    const GatePoint *ends=config->gates[gate];
    const float from=direction*gateSignedSide(&ends[0],&ends[1],previous);
    const float to=direction*gateSignedSide(&ends[0],&ends[1],current);
    if (!isfinite(from) || !isfinite(to)) {
        touch->pending=false;
        return false;
    }
    const bool pending=touch->pending;
    if (pending && from==0.0f && to==0.0f &&
        previous->x==current->x && previous->z==current->z) return false;
    touch->pending=false;

    const bool fromRear=from<0.0f;
    const bool departing=pending && from==0.0f && to>0.0f;
    if (!(fromRear && to>=0.0f) && !departing) return false;
    int32_t stamp;
    if (eventGateCrossing(config,gate,clock,previous,current,&stamp)!=GATE_POINT) return false;
    if (to==0.0f) {
        touch->pending=true;
        touch->crossingMs=stamp;
        return false;
    }
    *crossing=departing ? touch->crossingMs : stamp;
    return true;
}

void eventAdvanceStart(RaceEvent *event)
{
    if (event->phase==EVENT_RESULTS) return;
    /* One native frame: TIMER 0x8c098278, then PRESENTATION 0x8c074204 (go flag). */
    raceStartTimer(&event->start,eventTickRate(&event->config),false);
    raceStartPresentation(&event->start);
}

unsigned eventCompletedLapRows(const RaceEvent *event)
{
    unsigned capacity=event->config.laps ? EVENT_MAX_LAPS : EVENT_MAX_LAPS-1;
    return event->completed<capacity ? event->completed : capacity;
}

bool eventStepGates(RaceEvent *event, const GatePoint *previous, const GatePoint *current)
{
    if (event->phase==EVENT_RESULTS) return false;
    if (event->phase==EVENT_COUNTDOWN) {
        /* main.c reads eventCanDrive before the next step, so look one frame ahead: the car
         * drives on the first frame where the hold 0x8c03cd06 releases it (go && now >= stamp+delay;
         * frame 121 at 30 Hz with the retail 4.0 s delay). */
        RaceStart next=event->start;
        event->phaseTicks++;
        if (raceStartTimer(&next,eventTickRate(&event->config),false)) {
            raceStartPresentation(&next);
            if (!raceStartHeld(&next,eventDelay(&event->config))) event->phase=EVENT_APPROACH;
        }
        return false;
    }
    event->clock+=raceClockStep(event->config.refresh,event->config.blanks);
    int32_t crossing;
    if (!eventGateCrossing(&event->config,event->nextGate,event->clock,previous,current,&crossing))
        return false;
    event->crossingMs=crossing;
    event->crossings++;
    if (event->phase==EVENT_APPROACH) {
        event->phase=EVENT_RACING;
        event->startMs=crossing;
    } else {
        unsigned row=eventCompletedLapRows(event);
        event->times[row][2-event->split]=crossing-event->startMs;
        if (++event->split==3) {
            event->lastMs=event->times[row][0];
            if (event->lastMs<event->bestMs) event->bestMs=event->lastMs;
            event->startMs=crossing;
            event->split=0;
            if (++event->completed==event->config.laps) event->phase=EVENT_RESULTS;
            else if (!event->config.laps && row==EVENT_MAX_LAPS-1) {
                /* The unrestricted ledger keeps 31 finished laps and one scratch row. */
                memmove(event->times,event->times+1,(EVENT_MAX_LAPS-1)*sizeof event->times[0]);
                memset(event->times[EVENT_MAX_LAPS-1],0,sizeof event->times[0]);
            }
        }
    }
    event->nextGate=(event->nextGate+1)%3;
    return true;
}

bool eventStep(RaceEvent *event, const GatePoint *previous, const GatePoint *current)
{
    eventAdvanceStart(event);
    return eventStepGates(event,previous,current);
}
