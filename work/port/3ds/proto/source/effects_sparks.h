/* Wall contact sparks: the original SPARKS task (update 0x8c04e8f4, draw 0x8c04e4fe/0x8c04e0fc). Pure C,
 * checked bit for bit against tools/effects_particles_oracle.py. qa/evidence/E14-smoke-sparks-weather.md
 * section 3. They are simulated but not drawn: see EFFECTS_SPARKS_DRAW. */
#ifndef MSR_EFFECTS_SPARKS_H
#define MSR_EFFECTS_SPARKS_H

#include "effects_particle_common.h"

/* The original draws its streaks with a wrong texture number (a draw-mode number, not a texture index), so
 * what it samples is whatever video memory holds there: zero in two emulator savestates, which would add
 * nothing. Unproven on hardware. Settled by: a capture from a real Dreamcast (or a retail video) of a car
 * scraping a wall at speed in a dark scene, showing whether orange streaks appear. Setting this to 1 draws
 * the intended streaks untextured, which is a deliberate difference unless that capture shows them. */
#ifndef EFFECTS_SPARKS_DRAW
#define EFFECTS_SPARKS_DRAW 0
#endif

enum { SPARK_BURSTS = 20, SPARK_STREAKS = 8 };

typedef struct {
    float pos[3], dir[3];
    int32_t life, count, age;
    float floor;
    uint32_t colour0, colour1;
    struct { float current[3], previous[3]; } streak[SPARK_STREAKS];
} SparkBurst;

typedef struct { SparkBurst burst[SPARK_BURSTS]; } Sparks;

_Static_assert(sizeof(SparkBurst) == 0xf0, "the original's 0xf0 byte record");

void sparksReset(Sparks *sparks);
/* Once per race tick, never while paused: steps every burst, then tries one new burst per car. records[i] as
 * in smokeTick; cameraX is the camera's world x; rand is the shared state. */
void sparksTick(Sparks *sparks, const uint8_t *const records[], unsigned count, float cameraX, uint32_t *rand);
/* ARGB of a burst with `life` ticks left (1..8); 0 in the colour bytes means not drawn. */
uint32_t sparksColour(int life, uint32_t colour0, uint32_t colour1);
/* All streaks as additive quads, pulled toward the camera as the original does. Returns a multiple of 3. */
size_t sparksTriangles(const Sparks *sparks, const EffectCamera *camera, EffectVertex *out, size_t capacity);

#endif
