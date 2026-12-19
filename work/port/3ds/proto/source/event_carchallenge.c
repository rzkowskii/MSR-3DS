#include "event_carchallenge.h"
#include "eventrules.h"
#include <stdio.h>
#include <string.h>

static const MenusEvent *challengeOf(const MenusFlow *f, int car)
{
    if (!f->pack || car<0 || car>=f->pack->carCount) return NULL;
    int race=f->pack->cars[car].challengeRace;
    if (race<0 || race>=f->pack->eventCount || f->pack->events[race].mode!=EVENT_CAR_CHALLENGE) return NULL;
    return &f->pack->events[race];
}

static bool opened(const MenusFlow *f, int car)
{
    for (int g=0;g<f->pack->carGroupCount && g<CAR_GROUP_MAX;g++) {
        const MenusCarGroup *group=&f->pack->carGroups[g];
        if (car>=group->firstCar && car<group->firstCar+group->carCount) return f->profile.carGroupOpen[g];
    }
    return false;
}

int evcCars(const MenusFlow *f, int out[], int capacity)
{
    int n=0;
    for (int car=0;f->pack && car<f->pack->carCount && n<capacity;car++)
        if (challengeOf(f,car) && opened(f,car)) out[n++]=car;
    return n;
}

int evcVehicle(const MenusFlow *f, int car, int from, int step)
{
    if (!f->pack || car<0 || car>=f->pack->carCount) return 0;
    const char *ident=f->pack->cars[car].ident;
    int count=f->pack->vehicleCount;
    if (!step && from>0 && from<=count && !strcmp(f->pack->vehicles[from-1].carId,ident)) return from;
    int at=step && from>0 && from<=count ? from-1 : step<0 ? 0 : -1;
    for (int i=0;i<count;i++) {
        at=(at+(step<0 ? -1 : 1)+count)%count;
        if (!strcmp(f->pack->vehicles[at].carId,ident)) return at+1;
    }
    return 0;
}

const char *evcBlocker(const MenusFlow *f, int car)
{
    const MenusEvent *e=challengeOf(f,car);
    if (!e) return "This car has no challenge";
    if (!opened(f,car)) return "Car not available yet";
    if (f->profile.carChallengeSlot<0) return "No empty garage slot";
    if (!evcVehicle(f,car,0,0)) return "This car's data is not in the pack";
    if (e->circuitCount!=1 || e->timeMs<=0) return "Challenge data not usable";
    return NULL;
}

bool evcSelected(const MenusFlow *f, int race)
{
    return f->carChallengeActive && race>=0 && f->selectedEvent==race &&
           challengeOf(f,f->carChallengeCar) && f->pack->cars[f->carChallengeCar].challengeRace==race;
}

bool evcBegin(MenusFlow *f, int car)
{
    const char *why=evcBlocker(f,car);
    if (why) { f->message=why; return false; }
    if (!f->carChallengeActive) {
        f->carChallengePrevious=f->vehicleChoice;
        f->carChallengePreviousMissing=f->vehicleSelectionMissing;
    }
    f->carChallengeActive=true;
    f->carChallengeCar=car;
    f->carChallengeSlot=f->profile.carChallengeSlot;
    f->vehicleChoice=evcVehicle(f,car,f->vehicleChoice,0);
    f->vehicleSelectionMissing=false;
    f->source=MENUS_SRC_CHAPTER;
    f->selectedEvent=f->pack->cars[car].challengeRace;
    f->timedRunLimitMs=f->hotlapTargetMs=0;
    f->handicapSec=f->requestValue=0;
    return true;
}

void evcCancel(MenusFlow *f)
{
    if (!f->carChallengeActive) return;
    f->carChallengeActive=false;
    f->vehicleChoice=f->carChallengePrevious;
    f->vehicleSelectionMissing=f->carChallengePreviousMissing;
}

void evcLine(const MenusFlow *f, int car, char *out, size_t capacity)
{
    const MenusEvent *e=challengeOf(f,car);
    if (!e) { snprintf(out,capacity,"?"); return; }
    if (e->timeMs<=0) { snprintf(out,capacity,"%s unavailable",f->pack->cars[car].ident); return; }
    snprintf(out,capacity,"%s %ld.%03ld",f->pack->cars[car].ident,
             (long)(e->timeMs/1000),(long)(e->timeMs%1000));
}
