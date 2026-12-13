#ifndef MSR_DRIVE_REPLAY_H
#define MSR_DRIVE_REPLAY_H
#include "race.h"
#include "route.h"
/* Original diagnostic driver, not retail AI. Steers/throttles the same physics
 * as user input; never moves or snaps the vehicle to the route. */
void driveReplayInput(const Route *route, const Race *race, float laneOffset, float *steer, float *pedal);
#endif
