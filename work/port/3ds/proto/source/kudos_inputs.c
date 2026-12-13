#include "kudos_inputs.h"
#include "kudos_setup.h"
#include <stdlib.h>
#include <string.h>

static float carScale(const MenusPack *pack, const char *carId)
{
    if (!pack || !carId || !carId[0]) return 0.0f;
    for (int i=0;i<pack->carCount;i++)
        if (!strcmp(pack->cars[i].ident,carId)) return pack->cars[i].scale;
    return 0.0f;
}

bool kudosInputsSolo(const MenusPack *pack, const char *carId, int32_t chapter, int32_t targetMs,
                     KudosContext *out)
{
    float scale=carScale(pack,carId);
    if (!out || scale==0.0f || chapter<0 || chapter>=pack->chapterCount) return false;
    return kudosContextInit(out,targetMs,chapter,pack->chapterCount,scale,
                            strtof(menusVar(pack,"GeneralCarBaseTime","0"),NULL),
                            strtof(menusVar(pack,"GeneralCarFastestTime","0"),NULL));
}

bool kudosInputsVersus(const MenusPack *pack, const char *carId, int race, KudosCars *out)
{
    float scale=carScale(pack,carId);
    if (!out || scale==0.0f || race<0 || race>=pack->eventCount) return false;
    const MenusEvent *e=&pack->events[race];
    if (!e->rivalCount || e->chapter<0) return false;
    KudosCars cars={.player=scale,.rivals=e->rivalCount,.chapterCount=pack->chapterCount};
    for (int i=0;i<e->rivalCount;i++) {
        cars.rival[i]=e->rivalCar[i]<pack->carCount ? pack->cars[e->rivalCar[i]].scale : 0.0f;
        if (cars.rival[i]==0.0f) return false;
    }
    *out=cars;
    return true;
}
