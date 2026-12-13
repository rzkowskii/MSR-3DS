/* attract_overlay.c: see attract_overlay.h. */
#include "attract_overlay.h"

#include <math.h>

/* 0x8c114630 start times (seconds); 8 s window, 2 s fade-in, 2 s fade-out.
 * Banner 5 (63 s+) stays at alpha 1.0 until the demo ends (0x8c078bd4 iVar == 5 check). */
static const float STARTS[ATTRACT_BANNER_COUNT] = {3.0f, 13.0f, 23.0f, 43.0f, 53.0f, 63.0f};

void attractOverlayEval(float elapsedSec, AttractOverlayState *out)
{
	out->bannerIndex = -1;
	out->bannerAlpha = 0.0f;
	if (elapsedSec < 0.0f) elapsedSec = 0.0f;
	for (int i = 0; i < ATTRACT_BANNER_COUNT; i++) {
		if (i == ATTRACT_BANNER_COUNT - 1 && elapsedSec >= STARTS[i] + 2.0f) {
			out->bannerIndex = i;
			out->bannerAlpha = 1.0f;
			break;
		}
		float dt = elapsedSec - STARTS[i];
		if (dt >= 0.0f && dt < 8.0f) {
			out->bannerIndex = i;
			if (dt < 2.0f) out->bannerAlpha = dt * 0.5f;
			else if (dt > 6.0f && i < ATTRACT_BANNER_COUNT - 1) out->bannerAlpha = (8.0f - dt) * 0.5f;
			else out->bannerAlpha = 1.0f;
			break;
		}
	}
	/* 0x8c02fb40() millisecond phases for REC (> 1000) and PRESS START (> 666). */
	int ms2000 = (int)fmodf(elapsedSec * 1000.0f, 2000.0f);
	int ms1333 = (int)fmodf(elapsedSec * 1000.0f, 1333.0f);
	out->showRecIcon = ms2000 > 1000;
	out->showPressStart = ms1333 > 666;
}
