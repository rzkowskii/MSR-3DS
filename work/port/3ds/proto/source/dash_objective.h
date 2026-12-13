#ifndef MSR_DASH_OBJECTIVE_H
#define MSR_DASH_OBJECTIVE_H
#include <stddef.h>
#include <stdint.h>
/* One-line dashboard objective per EventSetup.mode (0 HOTLAP .. 8 CAR CHALLENGE).
 * Opponent modes (3 ONE ON ONE, 4 HEAD TO HEAD, 5 STREET RACE, 7 CHAMPIONSHIP) show the win condition, never a
 * 0:00.000 time. targetMs<=0 means "no time target". gapMs: lead (+) / deficit (-) vs the nearest opponent in ms,
 * only shown when gapValid. */
void dashObjectiveText(unsigned mode, int32_t targetMs, int gapValid, int32_t gapMs, char *out, size_t cap);
#endif
