/* Loads the car lamp data and glow texture from <pack root>effects/ and draws the lamps through
 * effects_draw.h. Used by effects_world.c. A pack without the files draws nothing. */
#ifndef MSR_EFFECTS_FLARE_DRAW_H
#define MSR_EFFECTS_FLARE_DRAW_H

#include <3ds.h>
#include <citro3d.h>
#include <stdbool.h>
#include <stdint.h>
#include "effects_rain.h" /* RainLamp */

/* effects/car_lamps.bin + flare.tex (tools/car_lamps_pack.py). topRoot ends in '/'. */
bool effectsFlareLoad(const char *topRoot, const char *vehicleId);
void effectsFlarePlaceVram(void);
void effectsFlareUnload(void);
void effectsFlareReset(void);
/* Resolves an opponent slot's lamp coordinates from the loaded car_lamps.bin image (no file I/O). */
void effectsFlareSetSlot(unsigned slot, const char *vehicleId);
/* Copies slot's EFFECTS_LAMP_HEAD local coordinate into out (for effectsBeamDraw); false if unloaded. */
bool effectsFlareHeadLamp(unsigned slot, float out[3]);
/* Active main-view focal lengths in original 640x480 pixels (0 = default 480 / 432). */
void effectsFlareSetLens(float focalX, float focalY);
/* Once per 30 Hz tick; records[i] is car slot i, NULL where there is no car. */
void effectsFlareTickCars(const uint8_t *const records[], unsigned count, bool headlights);
/* Between effectsDrawBegin(view, ...) and effectsDrawEnd(), after the opaque scene. mirror: view is the rear
 * mirror's camera. */
void effectsFlareDraw(const C3D_Mtx *view, const float eye[3], const uint8_t *const records[], unsigned count,
                      bool headlights, bool mirror);
/* The lit lamps of every car for the rain pass; returns the number written to out. */
unsigned effectsFlareRainLamps(const float eye[3], const uint8_t *const records[], unsigned count, bool headlights,
                               RainLamp *out, unsigned capacity);

#endif
