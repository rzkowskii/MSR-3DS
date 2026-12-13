#include "residency.h"
#include <stdio.h>
#include <string.h>

void residencyBegin(ResidencyClock *c, unsigned *sessionCounter, uint64_t now, double ticksPerSecond)
{
    memset(c, 0, sizeof *c);
    c->session = sessionCounter ? ++*sessionCounter : 1;
    c->ticksPerMs = ticksPerSecond > 0 ? ticksPerSecond / 1000.0 : 1.0;
    c->start = c->last = now;
}

static double toMs(const ResidencyClock *c, uint64_t from, uint64_t to)
{
    return to >= from ? (double)(to - from) / c->ticksPerMs : 0.0;  /* a tick source never runs backwards; clamp anyway */
}

double residencyMark(ResidencyClock *c, const char *name, uint64_t now, uint32_t linearFree)
{
    double ms = toMs(c, c->last, now);
    c->last = now;
    if (c->count < RESIDENCY_MAX_PHASES) {
        c->name[c->count] = name;
        c->ms[c->count] = ms;
        c->linearFree[c->count] = linearFree;
        c->count++;
    } else c->dropped++;
    return ms;
}

double residencyElapsedMs(const ResidencyClock *c, uint64_t now) { return toMs(c, c->start, now); }

void residencyPhysicsTick(ResidencyClock *c, uint64_t ticks)
{
    c->physicsCount++;
    c->physicsTicks += ticks;
    if (ticks > c->physicsMaxTicks) c->physicsMaxTicks = ticks;
}

void residencyPhysicsTotals(const ResidencyClock *c, unsigned long long *count, double *avgMs, double *maxMs)
{
    *count = c->physicsCount;
    *avgMs = c->physicsCount ? toMs(c, 0, c->physicsTicks) / c->physicsCount : 0.0;
    *maxMs = toMs(c, 0, c->physicsMaxTicks);
}

int residencyFormat(const ResidencyClock *c, char *out, size_t size)
{
    int total = 0;
    if (size) out[0] = 0;
    for (unsigned i = 0; i < c->count; i++) {
        size_t used = (size_t)total < size ? (size_t)total : size;
        int n = snprintf(out + used, size - used, "%s%s=%.1f", i ? " " : "", c->name[i], c->ms[i]);
        if (n < 0) return n;
        total += n;
    }
    if (c->dropped) {
        size_t used = (size_t)total < size ? (size_t)total : size;
        int n = snprintf(out + used, size - used, " dropped=%u", c->dropped);
        if (n < 0) return n;
        total += n;
    }
    return total;
}
