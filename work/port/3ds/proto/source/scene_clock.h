#ifndef MSR_SCENE_CLOCK_H
#define MSR_SCENE_CLOCK_H

#include <stdbool.h>
#include "citytime.h"

typedef enum {
    SCENE_DAWN = 1,
    SCENE_DAY,
    SCENE_DUSK,
    SCENE_NIGHT,
} ScenePhase;

/* Select the ordinary race's scene from a valid Gregorian console date and
 * the home GMT offset in whole hours. The caller supplies both clock inputs.
 * On failure, leave the output unchanged. */
bool sceneClockSelect(const char *circuit, const CityDate *rtc, int homeGmt, ScenePhase *phase);
bool sceneSkyName(const char *circuit, ScenePhase phase, unsigned variant, char out[8]);

#endif
