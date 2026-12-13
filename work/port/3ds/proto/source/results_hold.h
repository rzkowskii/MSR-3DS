/* 4.1: the results screen holds 15 s after the finish (raceStartExitDue). The original has this wait once, on
 * the race screen, and its results page then waits for CONTINUE (qa/evidence/E20): see resultsHoldApplies. The clock is state that must be
 * cleared whenever the flow leaves MENUS_RESULTS by any path (Retry, Next stage, exit) and at session start,
 * or a later results screen starts with a stale stamp and exits early. Host/unit tested only. */
#ifndef RESULTS_HOLD_H
#define RESULTS_HOLD_H
#include <stdbool.h>
#include "race_start.h"

typedef struct { float clock, stamp; } ResultsHold;

static inline void resultsHoldReset(ResultsHold *h) { h->clock = h->stamp = 0.0f; }

/* One results frame of dt seconds. The clock starts at 1.0 so a zero stamp means not finished.
 * Returns true when the exit is due (and clears the clock). */
static inline bool resultsHoldTick(ResultsHold *h, float dt)
{
	if (h->stamp == 0.0f) h->stamp = h->clock = 1.0f;
	h->clock += dt;
	if (!raceStartExitDue(h->clock, h->stamp)) return false;
	return true;
}

/* Whether the results page leaves by itself. Not between the circuits of a series, and not when the race screen
 * has already held the 15 s (raceHeld: the AI drove on after the player's finish, ai_race.h). A race without
 * that hold shows the page over the finished race, and the page's clock is then the one wait. */
static inline bool resultsHoldApplies(bool stageComplete, bool raceHeld) { return !stageComplete && !raceHeld; }

static inline float resultsHoldElapsed(const ResultsHold *h) { return h->clock - h->stamp; }
#endif
