/* Rain streaks: the original RAINDROPS task (init 0x8c04c378, update 0x8c04c7bc, render 0x8c04c5a8). Pure C,
 * checked bit for bit against tools/effects_particles_oracle.py. qa/evidence/E14-smoke-sparks-weather.md
 * section 4. Snow does not exist in the original. */
#ifndef MSR_EFFECTS_RAIN_H
#define MSR_EFFECTS_RAIN_H

#include <stdbool.h>
#include "effects_particle_common.h"

enum { RAIN_DROPS = 300 };
#define RAIN_COLOUR 0x18181818u /* a drop's head colour (ARGB) until a car lamp lights it */

typedef struct {
    float head[3], tail[3], floor;
    int32_t state;   /* 0 falling, 4 landed, 5 never placed */
    uint32_t colour; /* ARGB at the head; lamps add to it, landing resets it */
} RainDrop;

typedef struct {
    RainDrop drop[RAIN_DROPS];
    float eye[3], previousEye[3], forward[3]; /* the camera now and one race tick before */
    float right[3];                           /* the same camera's screen-right axis, for rainLight */
    bool seen;
} Rain;

/* One lit car lamp, as the lamp draw leaves it for the rain pass (effects_flare.c fills it). */
typedef struct {
    float position[3];  /* world */
    float direction[3]; /* the lamp's own (0, 0, +-1): the original does NOT turn it with the car */
    float strength;     /* facing * size: the reach is ten times this */
    uint32_t colour;    /* ARGB, already dimmed by the facing */
} RainLamp;

void rainReset(Rain *rain);
/* Once per drawn frame, before rainTriangles: the camera that draws it and the race ticks run since the last
 * call. The original draws once per tick and takes the camera's motion from two drawn frames; the port can
 * draw more or fewer frames than ticks, so the motion is kept per tick: a frame with no tick changes nothing,
 * and one that follows several ticks takes their average. */
void rainFrame(Rain *rain, const EffectCamera *camera, unsigned ticks);
/* Once per race tick, never while paused. level is the event's Rain 0..5: nothing below 2. Does nothing
 * before the first drawn frame. */
void rainTick(Rain *rain, int level, uint32_t *rand);
/* The lamp rain pass 0x8c04d3a0 -> 0x8c04d1bc for one lamp and `times` drawn frames of the original (one add of
 * times x the step is the same as that many held adds): it draws nothing, it adds the
 * lamp's colour to the drops near it, up to 0x40 a channel. It uses the camera of the last rainFrame, so call
 * it before this frame's rainFrame, as the original's CARS render runs before its RAINDROPS render. */
void rainLight(Rain *rain, int level, const RainLamp *lamp, unsigned times);
/* Drops drawn at a level: 75, 150, 225, 300 for levels 2..5. */
unsigned rainDrawn(int level);
/* The falling drops as additive quads that fade out toward the tail. Returns a multiple of 3. */
size_t rainTriangles(const Rain *rain, int level, const EffectCamera *camera, EffectVertex *out, size_t capacity);
/* The same for another view (the rear mirror), whose camera moved by motion in one race tick: the original
 * keeps each view's previous camera by itself (0x8c52ad80 + 64 * view, 0x8c04c5cc). */
size_t rainTrianglesMoved(const Rain *rain, int level, const EffectCamera *camera, const float motion[3],
                          EffectVertex *out, size_t capacity);

#endif
