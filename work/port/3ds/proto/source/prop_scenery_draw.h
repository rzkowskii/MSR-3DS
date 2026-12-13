/* Load and draw of the animated scenery (prop_scenery.c) through effects_draw. One instance.
 * A pack without effects/scenery.bin leaves every function a no-op. */
#ifndef MSR_PROP_SCENERY_DRAW_H
#define MSR_PROP_SCENERY_DRAW_H
#include <stdbool.h>

/* At race load. packRoot ends in '/'; night = the race's night scene; cars = cars in the race. */
bool propSceneryLoad(const char *packRoot, bool night, int cars);
/* The city clock the hands show. Call every frame: the original reads the RTC and rebuilds the city
 * clock at the start of every update pass, paused or not (0x8c02cbea -> 0x8c02d210 -> 0x8c011cfc), so the
 * hands move during a race. Without a call no hands are drawn. */
void propSceneryClock(int hour, int minute, int second);
void propSceneryReset(void);   /* race restart */
void propSceneryTick(void);    /* once per 30 Hz tick, not while paused */
/* Inside effectsDrawBegin/End. eye = camera position (3 floats); farLimit = the original view's far
 * distance (0 = unknown: no distance rejection); clipFar = the projection's far plane; sceneFog = the
 * scene has a fog table bound (false: nothing is fogged, as effects_draw would turn fog on regardless).
 * Draw before the port's sorted transparent city pass: the trains and hands write depth. */
void propSceneryDraw(const float eye[3], float farLimit, float clipFar, bool sceneFog);
void propSceneryUnload(void);
#endif
