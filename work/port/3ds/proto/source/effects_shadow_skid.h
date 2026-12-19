/* Car shadows, night headlight road beams, and skid marks in the race: pack textures, shared mark storage
 * and draw calls. Geometry is in shadow_car.c and effects_skid.c; this file only talks to effects_draw.
 * A pack without effects/shadow.tex and effects/tread.tex makes every call here do nothing (beam.tex is
 * optional for older packs). */
#ifndef MSR_EFFECTS_SHADOW_SKID_H
#define MSR_EFFECTS_SHADOW_SKID_H

#include <stdbool.h>
#include <stdint.h>
#include "vehicle_groundprobe.h"

/* packRoot ends with '/'. Made by tools/shadow_skid_pack.py. The textures are common to all circuits, so
 * the root is the pack's top folder, not a circuit sub-pack. */
bool effectsShadowSkidLoad(const char *packRoot);
void effectsShadowSkidPlaceVram(bool night);
void effectsShadowSkidUnload(void);
/* Race start and restart. */
void effectsShadowSkidReset(void);
/* A single car was put back or moved (its marks stay, its strips end). */
void effectsShadowSkidReleaseCar(unsigned car);
/* Once per race tick after the vehicle step: see skidTick. */
void effectsShadowSkidTick(const uint8_t *const records[], unsigned count, float cameraX);

/* Between effectsDrawBegin and effectsDrawEnd. Shadows first, then marks: the marks lie 0.02 higher and
 * both write depth, as the original does. fog is the race's Fog level 0..2; tvCamera is the original's
 * [0x8c53b73c + 4*view] != 0 flag (0x8c036120 / 0x8c03d8b4: divides fog fade range D by 3). */
void effectsShadowDraw(const VehicleGroundGrid *ground, const uint8_t *record, float halfX, float halfZ,
                       const float camera[3], int fog, bool tvCamera);
/* Night headlight road beam (0x8c0d0d70, "BeamTest"): additive, depth test on, depth write off, 0.03 above
 * the road. lamp is the car model's EFFECTS_LAMP_HEAD coordinate; viewed selects 10.0x5.5 vs 5.0x3.5. */
void effectsBeamDraw(const VehicleGroundGrid *ground, const uint8_t *record, const float lamp[3], bool viewed);
/* reach is the view's far distance, for the rear mirror (0 = no limit): the marks are model draws, left out
 * when farther than it plus 5 on any axis (0x8c093bb4; here per triangle, not per original strip). */
void effectsSkidDraw(const float camera[3], int fog, bool tvCamera, float reach);

#endif
