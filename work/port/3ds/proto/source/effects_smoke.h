/* Tyre smoke, grass and gravel debris and wet spray: the original SPRAY task (init 0x8c04ea28, update
 * 0x8c04ebfe, render 0x8c04fe90). Pure C, checked bit for bit against tools/effects_particles_oracle.py
 * (tools/check_effects_particles.py). qa/evidence/E14-smoke-sparks-weather.md section 2. */
#ifndef MSR_EFFECTS_SMOKE_H
#define MSR_EFFECTS_SMOKE_H

#include <stdbool.h>
#include "effects_particle_common.h"

/* 3DS display treatment for one RGB565 mip in 8x8 PICA tiles. */
void smokeFeather565(uint16_t *pixels, unsigned width, unsigned height);

enum { SPRAY_SLOTS = 240 }; /* one pool for all cars (0x8c532094) */

enum { SPRAY_SMOKE = 1, SPRAY_WET = 2, SPRAY_GRAVEL = 3, SPRAY_GRASS = 4 };

/* The seven texture ids the init looks up. Grass and the gravel names are not on the disc: the original
 * falls back to Smoke, Smoke, Smoke and Smoke2 (smokeDrawTexture). */
enum {
    SPRAY_TEX_SMOKE, SPRAY_TEX_SMOKE2, SPRAY_TEX_SMOKE3,
    SPRAY_TEX_GRASS, SPRAY_TEX_GRAVEL, SPRAY_TEX_GRAVEL2, SPRAY_TEX_GRAVEL3
};

typedef struct {
    float pos[3], vel[3];
    float floor, size, grow, life;
    uint8_t type, texture, alpha, wheel, car;
    uint8_t jitter[4];
    int16_t next; /* used list (newest first) or free list; -1 ends it */
} SprayParticle;

typedef struct {
    SprayParticle slot[SPRAY_SLOTS];
    int16_t used, free;
    uint16_t count;
    uint8_t debrisAlpha; /* 128 by day, 64 at night */
} Spray;

void smokeReset(Spray *spray, bool night);
/* Once per race tick, never while paused: ages every particle, then spawns for every car. records[i] is car
 * i's native record (NULL: not in the race); rain is the event's Rain 0..5; rand is the shared state. */
void smokeTick(Spray *spray, const uint8_t *const records[], unsigned count, int rain, uint32_t *rand);
/* Which of Smoke, Smoke2, Smoke3 (0..2) a particle's texture id is on this disc. */
unsigned smokeDrawTexture(uint8_t texture);
/* The visible particles that use draw texture 0..2, as additive screen-facing quads. viewedCar is the car an
 * attached (bumper or in-car) camera sits on, -1 for other views. Returns a multiple of 3. */
size_t smokeTriangles(const Spray *spray, unsigned drawTexture, const EffectCamera *camera, int viewedCar,
                      EffectVertex *out, size_t capacity);

#endif
