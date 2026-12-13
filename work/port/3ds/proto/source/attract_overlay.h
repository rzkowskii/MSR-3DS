/* attract_overlay.h: retail Attract Demo in-race HUD overlay (0x8c078bd4).
 * Pure C99, host-tested. Evidence: qa/evidence/V15-around-the-race.md section 3. */
#ifndef MSR_ATTRACT_OVERLAY_H
#define MSR_ATTRACT_OVERLAY_H

#include <stdbool.h>

#define ATTRACT_BANNER_COUNT 6

typedef struct {
	int bannerIndex;     /* -1 when none, else 0..5 matching 0x8c114618 / 0x8c114630 */
	float bannerAlpha;   /* 0..1 fade envelope (8 s window, 2 s fade-in/out; index 5 stays lit) */
	bool showRecIcon;    /* 0x8c078bd4: blink > 1000 ms (period 2000 ms) */
	bool showPressStart; /* 0x8c078bd4: blink > 666 ms (period 1333 ms) */
} AttractOverlayState;

/* Evaluate retail 0x8c078bd4 banner & blink states at elapsed demo seconds `elapsedSec`. */
void attractOverlayEval(float elapsedSec, AttractOverlayState *out);

#endif
