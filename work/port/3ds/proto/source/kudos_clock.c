#include "kudos_clock.h"
#include <math.h>
bool kudosClockTick(KudosClock *clock,float refresh,bool paused)
{
    if (!clock || !isfinite(refresh) || refresh<20 || refresh>120 ||
        !isfinite(clock->frames) || clock->frames<0 || !isfinite(clock->seconds)) return false;
    if (!paused) {
        float frames=clock->frames+1.0f,seconds=frames/refresh;
        if (!isfinite(frames) || !isfinite(seconds)) return false;
        *clock=(KudosClock){seconds,frames};
    }
    return true;
}
