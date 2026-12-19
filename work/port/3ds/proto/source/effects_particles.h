/* Tyre smoke, rain and sparks in the race: pack textures and draw calls. The simulation and geometry are in
 * effects_smoke.c, effects_rain.c and effects_sparks.c; this file only talks to effects_draw. A pack without
 * effects/smoke*.tex and effects/raindrop.tex makes every call here do nothing. */
#ifndef MSR_EFFECTS_PARTICLES_H
#define MSR_EFFECTS_PARTICLES_H

#include <3ds.h>
#include <citro3d.h>
#include <stdbool.h>
#include <stdint.h>
#include "effects_rain.h" /* RainLamp */

/* packRoot is the pack's top folder, ending in '/'. Made by tools/effects_particles_pack.py. */
bool effectsParticlesLoad(const char *packRoot, bool night);
void effectsParticlesPlaceVram(void);
void effectsParticlesUnload(void);
void effectsParticlesReset(void); /* race start and restart */
/* Tyre smoke setting (game+0x3324, 0x8c04ebfe): when false, existing particles age out without spawning new wheel smoke. */
void effectsParticlesSetSmoke(bool on);
/* Once per race tick after the vehicle step. records as in smokeTick; rain is the event's Rain 0..5. */
void effectsParticlesTick(const uint8_t *const records[], unsigned count, float cameraX, int rain);
/* QA camera-pose rain warm-up: resets rain, binds a stationary camera and ticks steady-state drops. */
void effectsParticlesPoseRain(const EffectCamera *camera, int rain);
/* True when this frame's rain drops can take light from car lamps (rain drawn, a race tick since the last draw). */
bool effectsParticlesLampsWanted(void);
/* Before effectsParticlesDraw: the lit car lamps tint the drops (the original's rain pass 0x8c04d3a0). */
void effectsParticlesLamps(const RainLamp *lamps, unsigned count);
/* Between effectsDrawBegin and effectsDrawEnd, once per frame. view is the frame's world-to-eye matrix and
 * eye its position; attached: the camera sits on car 0 (bumper and in-car views). */
void effectsParticlesDraw(const C3D_Mtx *view, C3D_FVec eye, bool attached);
/* The rear mirror's smoke and rain, before this frame's effectsParticlesDraw. view is the mirror camera's
 * unreversed matrix; its attached rule is the main view's (view 1 follows car 0). */
void effectsParticlesDrawMirror(const C3D_Mtx *view, C3D_FVec eye);

#endif
