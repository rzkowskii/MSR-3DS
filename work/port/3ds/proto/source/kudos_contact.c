#include "kudos_contact.h"
#include <math.h>
#include <string.h>

static int16_t addShort(int16_t value,int increment)
{
    uint16_t bits=(uint16_t)((int32_t)value+increment);int16_t result;
    memcpy(&result,&bits,sizeof result);return result;
}
static bool valid(const KudosContact *state,float now)
{
    return state && isfinite(now) && isfinite(state->cooldown) && isfinite(state->advantageStamp);
}
static void tick(KudosContact *state,float now)
{
    if (state->advantageStamp!=0) {
        /* Preserve the executable's subtraction direction. This differs from
         * the cooldown test below; do not silently turn it into now-stamp. */
        if (state->advantageStamp-now>=5.0f) {
            state->penaltyA=addShort(state->penaltyA,1);
            state->advantageStamp=0;
        } else if (state->progress>=state->maxProgress) state->advantageStamp=0;
    }
    if (state->cooldown!=0 && now-state->cooldown>3.0f) {
        state->maxProgress=0;
        state->cooldown=0;
    }
}
bool kudosContactTick(KudosContact *state,float now,bool eligible)
{
    if (!valid(state,now)) return false;
    if (eligible) tick(state,now);
    return true;
}
bool kudosContactHit(KudosContact *state,float now,uint16_t flags,
                      int16_t classification,bool eligible)
{
    if (!valid(state,now)) return false;
    if (!eligible) return true;
    state->advantageStamp=now;
    if (state->progress>state->maxProgress) state->maxProgress=state->progress;
    if (state->cooldown!=0) tick(state,now);
    else {
        if (flags&1) {state->cooldown=now;state->penaltyB=addShort(state->penaltyB,4);}
        if (flags&2) {state->cooldown=now;state->penaltyB=addShort(state->penaltyB,1);}
        if ((flags&8) && classification!=0) {
            state->cooldown=now;state->penaltyB=addShort(state->penaltyB,2);
        }
    }
    return true;
}

bool kudosContactFrame(KudosContact *state,float now,uint16_t flags,
                        int16_t classification,bool eligible)
{
    return flags&9 ? kudosContactHit(state,now,flags,classification,eligible) :
                     kudosContactTick(state,now,eligible);
}
