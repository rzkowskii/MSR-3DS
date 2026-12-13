#ifndef MSR_RESIDENCY_H
#define MSR_RESIDENCY_H
/* Load/teardown timing ledger for one race session (parity item 2.5).
 *
 * Retail loads each event's city, car and route data between the frontend and the countdown and frees it
 * after the results (MENUS.md 5.2; per-event reload is what lets consecutive events change city). The port
 * does the same per raceSession; this ledger times each load phase and the teardown so the hardware pause
 * between events can be measured (msr.log "RESIDENCY ..." lines) and compared with retail captures.
 *
 * Pure C, no libctru: the caller passes tick counts (svcGetSystemTick on 3DS) and the tick rate. */
#include <stddef.h>
#include <stdint.h>

#define RESIDENCY_MAX_PHASES 24

typedef struct {
    unsigned session;               /* 1-based count of sessions started in this process */
    double ticksPerMs;
    uint64_t start, last;
    unsigned count;
    const char *name[RESIDENCY_MAX_PHASES];
    double ms[RESIDENCY_MAX_PHASES];
    uint32_t linearFree[RESIDENCY_MAX_PHASES]; /* linear heap free bytes after the phase (0 if not given) */
    unsigned dropped;               /* marks past RESIDENCY_MAX_PHASES */
    uint64_t physicsTicks, physicsMaxTicks;
    unsigned long long physicsCount;
} ResidencyClock;

/* Starts a session: increments *sessionCounter (kept by the caller across sessions). */
void residencyBegin(ResidencyClock *c, unsigned *sessionCounter, uint64_t now, double ticksPerSecond);
/* Closes the phase that ran since the previous mark; returns its length in ms. name must be a literal. */
double residencyMark(ResidencyClock *c, const char *name, uint64_t now, uint32_t linearFree);
double residencyElapsedMs(const ResidencyClock *c, uint64_t now);
/* Physics work performed within this session, using the same clock as the load phases. */
void residencyPhysicsTick(ResidencyClock *c, uint64_t ticks);
void residencyPhysicsTotals(const ResidencyClock *c, unsigned long long *count, double *avgMs, double *maxMs);
/* "phase=ms phase=ms ..." (one decimal); returns the length snprintf would write. */
int residencyFormat(const ResidencyClock *c, char *out, size_t size);
#endif
