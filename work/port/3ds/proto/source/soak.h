/* soak.h - memory-growth soak tracker (item 6.3).  Feed one sample per lap/event
 * (e.g. linearSpaceFree(), heap high-water); reports least-squares growth/sample. */
#ifndef MSR_SOAK_H
#define MSR_SOAK_H
#include <stdint.h>
#define SOAK_MAX 4096
typedef struct { uint32_t n; double sx, sy, sxx, sxy; int64_t first, last, minv, maxv; } SoakSeries;
void   soakReset(SoakSeries *s);
void   soakAdd(SoakSeries *s, int64_t value);
double soakSlope(const SoakSeries *s);                 /* units per sample */
/* 1 = leak: slope beyond tol per sample AND net change beyond tolTotal */
int    soakLeaks(const SoakSeries *s, double tolPerSample, int64_t tolTotal);
/* Directed leak test: sign -1 when a falling series is the leak (free memory), +1 when a rising one is
 * (used memory).  Needs SOAK_MIN_SAMPLES samples; 0 below that. */
#define SOAK_MIN_SAMPLES 4
#define SOAK_TOL_PER_SAMPLE 1.0
#define SOAK_TOL_TOTAL (16*1024)
int    soakGrows(const SoakSeries *s, int sign);
/* The same rule for a count of open things (files, threads, blocks): it may only wobble, not climb. */
#define SOAK_COUNT_TOL_PER_SAMPLE 0.05
#define SOAK_COUNT_TOL_TOTAL 2
int    soakCountGrows(const SoakSeries *s);

#ifdef __3DS__
/* Soak recorder (queue F3, work/port/3ds/SOAK.md).  Writes only "SOAK ..." and "DRIVEPOS ..." lines to msr.log.
 * Start/Apt/Finish are called by lifecycle.c; main.c calls the other two.
 * sdmc:/3ds/msr3ds/soak.txt (any content), read once at start, gives more lines for a long console soak. */
int    soakLinearBlocks(void);           /* live linearAlloc blocks; -1 where libctru cannot say (host shim overrides) */
void   soakRunStart(void);
void   soakRunApt(int aptHookType);
/* Once per race frame: a few additions; reads memory every 600th frame, logs every 120th. */
void   soakRunFrame(float x, float z, float speed, uint32_t keysHeld);
void   soakRunRaceEnd(int sessionEnd);   /* after raceSession returned: memory is back at its baseline */
void   soakRunFinish(void);              /* before the log closes */
#endif
#endif
