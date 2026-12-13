#ifndef MSR_KUDOS_CLOCK_H
#define MSR_KUDOS_CLOCK_H
#include <stdbool.h>
typedef struct { float seconds,frames; } KudosClock;
/* Original 0x8c098278. One source timer update, gated by global pause state;
 * its placement relative to simulation/rendering still belongs to the caller. */
bool kudosClockTick(KudosClock *clock,float refresh,bool paused);
#endif
