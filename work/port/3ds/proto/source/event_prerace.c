#include "event_prerace.h"
#include "eventresult.h"
#include "eventrules.h"
#include <stdio.h>

/* km/h per mph and the upper speed bound factor, literals 0x8c065b38 / 0x8c112bbc. */
static float mphDivisor(void)
{
    union { uint32_t u; float f; } k={0x3fcdfd8bu};
    return k.f;
}

static bool speedType(const MenusEvent *e)
{
    return e->mode==EVENT_CHALLENGE && e->subtype>=CHALLENGE_TOPSPEED && e->subtype<=CHALLENGE_AVERAGESPLITSPEED;
}

static int speedIn(float kmh, bool mph)
{
    volatile float v=kmh;
    if (mph) v=v/mphDivisor();
    return (int)v;
}

bool evpChoice(const MenusEvent *e, bool mph, uint8_t savedFlags, int16_t savedField2, EvpChoice *out)
{
    if (!e || !e->hasRules) return false;
    EvpChoice c;
    if (e->mode==EVENT_STREET_RACE) {
        /* 0x8c0659f4 one circuit: place 1..opponents, default last-beatable place.
         * 0x8c0659b0 several: points Points..10 per circuit. */
        if (e->circuitCount<2) c=(EvpChoice){e->opponents,1,e->opponents,1};
        else c=(EvpChoice){e->points,e->points,e->circuitCount*10,1};
        if (c.high<c.low || c.high<=0) return false;
        if ((savedFlags&8) && savedField2>=c.low && savedField2<=c.high) c.value=savedField2;
    } else if (speedType(e)) {
        /* 0x8c065aa0: Speed .. 2 x Speed in the shown unit, default Speed. A won
         * record replaces it; bit 15 of +2 says the unit it was saved in. */
        c.low=speedIn(e->speed,mph);
        volatile float twice=e->speed*2.0f;
        c.high=speedIn(twice,mph);
        c.value=c.low;
        c.step=1;
        if (c.low<=0) return false;
        if (savedFlags&8) {
            int v=savedField2&0x7fff;
            bool savedMph=((uint16_t)savedField2&0x8000u)!=0;
            /* The range guard is on the value as saved: the truncated conversion
             * may land just under the bound, and the original proposes it. */
            volatile float twiceSaved=e->speed*2.0f;
            bool usable=v>=speedIn(e->speed,savedMph) && v<=speedIn(twiceSaved,savedMph);
            if (savedMph && !mph) { volatile float x=(float)v*mphDivisor(); v=(int)x; }
            else if (!savedMph && mph) { volatile float x=(float)v/mphDivisor(); v=(int)x; }
            if (usable) c.value=v;
        }
    } else if (e->mode==EVENT_CHALLENGE && e->subtype==CHALLENGE_OVERTAKE) {
        /* 0x8c065a70: (int) Overtake .. MaxOvertake, default Overtake. */
        c=(EvpChoice){(int)e->speed,(int)e->speed,e->maxOvertake,1};
        if (c.low<=0 || c.high<c.low) return false;
        if ((savedFlags&8) && savedField2>=c.low && savedField2<=c.high) c.value=savedField2;
    } else if (e->mode==EVENT_CHALLENGE && e->subtype==CHALLENGE_LAP) {
        /* 0x8c065a8a: 1000 ms .. Time in steps of 1000, default Time; a won
         * record holds it in hundreds of ms (0x8c065b1c). */
        c=(EvpChoice){e->timeMs,1000,e->timeMs,1000};
        if (c.high<c.low) return false;
        int saved=(int)savedField2*100;
        if ((savedFlags&8) && saved>=c.low && saved<=c.high) c.value=saved;
    } else return false;
    *out=c;
    return true;
}

void evpText(const MenusEvent *e, bool mph, int value, char *out, size_t capacity)
{
    if (e->mode==EVENT_STREET_RACE) {
        if (e->circuitCount<2) snprintf(out,capacity,"Finish place %d or better",value);
        else snprintf(out,capacity,"Score %d points",value);
        return;
    }
    if (e->subtype==CHALLENGE_OVERTAKE) {
        snprintf(out,capacity,"Overtake %d",value);
        return;
    }
    if (e->subtype==CHALLENGE_LAP) {
        snprintf(out,capacity,"Lap the rival in %d:%02d",value/60000,value/1000%60);
        return;
    }
    const char *what=e->subtype==CHALLENGE_TOPSPEED ? "Top speed" :
        e->subtype==CHALLENGE_TOPSPLITSPEED ? "Split speed" : "Average split";
    snprintf(out,capacity,"%s %d %s",what,value,mph ? "mph" : "km/h");
}

const char *evpChallengeBlocker(const MenusEvent *e)
{
    if (!e->hasRules) return "Rebuild the frontend pack for this challenge";
    if (e->subtype==CHALLENGE_OVERTAKE || e->subtype==CHALLENGE_LAP) {
        /* The opponents' data is checked by menusOpponentsBlocker. */
        EvpChoice choice;
        if (e->subtype==CHALLENGE_OVERTAKE && !e->maxOvertake) return "Rebuild the frontend pack for this challenge";
        if (e->circuitCount!=1 || !e->opponents || e->opponents>=EVR_SLOTS || !evpChoice(e,false,0,0,&choice))
            return "Challenge data not usable";
        return NULL;
    }
    if (!speedType(e)) return "Challenge type unused by the game";
    if (e->circuitCount!=1 || e->opponents || !(e->speed>=1.0f)) return "Challenge data not usable";
    return NULL;
}
