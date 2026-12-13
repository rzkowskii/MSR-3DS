#include "race_clock.h"

static float step(float refresh, int blanks)
{
    return 1000.0f / (refresh / (float)blanks);
}

int32_t raceClockStep(float refresh, int blanks)
{
    return (int32_t)step(refresh, blanks);
}

int32_t raceClockCrossing(int32_t clock, float refresh, int blanks, float fraction)
{
    float tick = step(refresh, blanks);
    int32_t partial = (int32_t)(tick * fraction);
    return (int32_t)(((float)clock - tick) + (float)partial);
}
