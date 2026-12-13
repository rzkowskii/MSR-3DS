#ifndef MSR_RACE_CLOCK_H
#define MSR_RACE_CLOCK_H

#include <stdint.h>

/* Source clock 0x8c07e0a8 and crossing timestamp 0x8c07e38c.
 * Caller supplies the original refresh rate and elapsed vertical blanks.
 * These do not read wall time or assume a display frame is a simulation tick.
 * Inputs: refresh > 0, blanks > 0, fraction in [0,1], clock in [0,36000000]. */
int32_t raceClockStep(float refresh, int blanks);
int32_t raceClockCrossing(int32_t clock, float refresh, int blanks, float fraction);

#endif
