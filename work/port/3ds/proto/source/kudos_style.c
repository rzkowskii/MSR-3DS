#include "kudos_style.h"
#include <math.h>
#include <string.h>

static int16_t shortBits(uint32_t value)
{
    uint16_t bits=(uint16_t)value;int16_t result;
    memcpy(&result,&bits,sizeof result);return result;
}

bool kudosStyleStep(KudosStyle *state,float speedFraction,float slip,float refresh,
                     bool contactActive,bool eligible)
{
    if (!state || !isfinite(speedFraction) || speedFraction<0 || speedFraction>1 ||
        !isfinite(slip) || slip<0 || slip>1.5707964f || !isfinite(refresh) ||
        refresh<20 || refresh>120 || !isfinite(state->accumulator) || state->accumulator<0)
        return false;
    int chain=(int)state->points-(int)state->anchor;
    if (chain<0 || chain>5) return false;
    if (!eligible) return true;
    KudosStyle next=*state;
    float minimum=(1609.300048828125f/(refresh*3600.0f))*20.0f;
    if (speedFraction<minimum || slip<1.4999999621068127e-05f) {
        if (chain) {
            next.points=shortBits((int32_t)next.anchor+chain*chain);
            next.chains=shortBits((int32_t)next.chains+1);
        }
        next.anchor=next.points;
        next.accumulator=0;
    } else next.accumulator+=slip;
    chain=(int)next.points-(int)next.anchor;
    /* Native reads one word beyond the five threshold floats for chain 5;
     * that word is a negative float in this executable. For nonnegative
     * accumulation it always admits the contact-reset branch, while the
     * separate chain<5 guard prevents a sixth step. Avoid that invalid read. */
    static const float thresholds[5]={0.5f,2.0f,6.0f,11.0f,17.0f};
    if (chain==5 || next.accumulator>thresholds[chain]) {
        if (contactActive) next.points=next.anchor;
        else if (chain<5) next.points=shortBits((int32_t)next.points+1);
    }
    if (contactActive) next.accumulator=0;
    if (!isfinite(next.accumulator)) return false;
    *state=next;
    return true;
}
