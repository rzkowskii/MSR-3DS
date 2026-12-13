#include "event_distance.h"
#include <math.h>
#include <string.h>

void evdStart(EvDistance *d)
{
    d->driven = 0.0f;
    d->lastLap = 0.0f;
}

void evdStartAt(EvDistance *d, float start)
{
    d->driven = start;
    d->lastLap = 0.0f;
}

void evdTick(EvDistance *d, const uint8_t *car)
{
    uint32_t control;
    float vx, vz;
    if (!car) return;
    memcpy(&control, car + 0x418, 4);
    if (control == 2) return;
    memcpy(&vx, car + 0x40, 4);
    memcpy(&vz, car + 0x48, 4);
    float speed = sqrtf(vz * vz + vx * vx);
    if (speed > 0.005f) d->driven += speed;
}

void evdLap(EvDistance *d)
{
    d->lastLap = d->driven;
}
