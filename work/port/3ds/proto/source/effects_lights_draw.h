/* Loads one area's light sprites from <circuit root>effects/ and draws them through effects_draw.h.
 * Used by effects_world.c. A pack without the files draws nothing. */
#ifndef MSR_EFFECTS_LIGHTS_DRAW_H
#define MSR_EFFECTS_LIGHTS_DRAW_H

#include <3ds.h>
#include <citro3d.h>
#include <stdbool.h>

/* effects/lights_day.bin + light_day.tex, or lights_night.bin + light_night.tex and light_night_bar.tex. circuitRoot ends in '/'. */
bool effectsLightsLoad(const char *circuitRoot, bool night);
void effectsLightsPlaceVram(void);
void effectsLightsUnload(void);
/* Active main-view focal lengths in original 640x480 pixels (0 = default 480 / 432). */
void effectsLightsSetLens(float focalX, float focalY);

/* Between effectsDrawBegin(view, ...) and effectsDrawEnd(). Day sprites write depth (cut-out, fogged when
 * sceneFog): draw them with the opaque scene. Night sprites add light without writing depth: draw them
 * after the transparent city pass. eye is the camera in the city's coordinates; mirror: view is the rear mirror's. */
void effectsLightsDraw(const C3D_Mtx *view, const float eye[3], bool sceneFog, bool mirror);

#endif
