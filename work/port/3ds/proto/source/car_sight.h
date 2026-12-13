#ifndef MSR_CAR_SIGHT_H
#define MSR_CAR_SIGHT_H
/* How far the original draws a car in a one-player race (qa/evidence/E13-city-draw-rules.md section 5, 0x8c038824;
 * thresholds set at 0x8c03b444): its coarsest model, level 5, is drawn while
 * (dx^2 + dz^2) * (320 / camera_zoom) < 250000, dx and dz from the camera, and no car beyond that.
 * camera_zoom is the camera block's +0x58: 320 except for the trackside TV cameras.
 * The port has one model per car, which is finer than any of the original's levels, and draws it this far. */
#include <stdbool.h>

#define CAR_SIGHT_ZOOM 320.0f
#define CAR_SIGHT_KEY 250000.0f

/* zoom 0 or less: the usual one. */
static inline bool carInSight(float dx, float dz, float zoom)
{
	const float scale = CAR_SIGHT_ZOOM / (zoom > 0.0f ? zoom : CAR_SIGHT_ZOOM);
	return (dx * dx + dz * dz) * scale < CAR_SIGHT_KEY;
}

#endif
