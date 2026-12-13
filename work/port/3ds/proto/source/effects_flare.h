/* Car lamp glows and their star streaks: head, running tail, brake and reverse lamps of every car (the
 * original's 0x8c0aaf72 -> 0x8c047ca0 -> 0x8c046978). Plain code, no platform headers; effects_flare_draw.c
 * loads the files and draws. Facts and oracle receipt: qa/evidence/V2b-lights.md.
 *
 * The FLARE001..004 lens-flare chain in the same routine belongs to a record type no car lamp has, so it
 * never runs in a race and is not here. The rain-only extra pass 0x8c04d3a0 draws nothing itself: it tints the
 * rain drops, so effectsFlareLights only lists the lit lamps for rainLight (effects_rain.h). */
#ifndef MSR_EFFECTS_FLARE_H
#define MSR_EFFECTS_FLARE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "effects_lights.h" /* the camera and the original-screen helpers */
#include "effects_rain.h"   /* RainLamp */
#include "effects_vertex.h"

enum { EFFECTS_FLARE_SLOTS = 6 }; /* the original's per-car table has one row per car slot */
enum { EFFECTS_LAMP_HEAD, EFFECTS_LAMP_TAIL, EFFECTS_LAMP_BRAKE, EFFECTS_LAMP_REVERSE, EFFECTS_LAMPS };
enum {
    EFFECTS_FLARE_GLOW_VERTICES = 8 * 2 * 6,   /* one car: eight lamps, two glows each */
    EFFECTS_FLARE_STREAK_VERTICES = 6 * 4 * 6, /* six lamps with streaks, four each */
    EFFECTS_FLARE_CAR_LAMPS = 8                /* head, brake, tail and reverse pairs */
};

typedef struct {
    float lamp[EFFECTS_LAMPS][3]; /* car record coordinates, left lamp; the pair is mirrored in x */
    uint32_t flags;               /* car file spec +0x174 */
} EffectsFlareModel;

typedef struct {
    EffectsFlareModel model;
    struct {
        float size, aspect;
        uint32_t headColour; /* ARGB */
    } slot[EFFECTS_FLARE_SLOTS];
    uint8_t streakTint[3]; /* the middle texel of the texture the streaks are drawn with */
} EffectsFlareData;

typedef struct {
    float fade[3]; /* head/tail, brake, reverse: 0..1 */
} EffectsFlareState;

/* An effects/car_lamps.bin image (tools/car_lamps_pack.py), taking the record of this vehicle id. False (out
 * cleared) for a malformed image or an unknown id. */
bool effectsFlareParse(EffectsFlareData *out, const void *data, size_t size, const char *vehicleId);
/* Looks up one car model's lamp coordinates and flags in a validated car_lamps.bin image. */
bool effectsFlareParseModel(EffectsFlareModel *out, const void *data, size_t size, const char *vehicleId);

/* Once per 30 Hz tick per car. record is the native 0x508-byte car record; headlights is the original's
 * car+0x3cc: a night race, or event Fog 2. */
void effectsFlareTick(EffectsFlareState *state, const uint8_t *record, bool headlights);

/* One car's lamps for this view. glow takes the FLARE002 quads, streak the untextured streaks; both are
 * additive. Capacities are in vertices; the two counts are added to. A car that does not fit is cut short. */
void effectsFlareBuild(const EffectsFlareData *data, const EffectsFlareState *state, const uint8_t *record,
                       unsigned slot, bool headlights, const EffectsLightCamera *camera, EffectVertex *glow,
                       size_t glowCapacity, size_t *glowCount, EffectVertex *streak, size_t streakCapacity,
                       size_t *streakCount);

/* The same car's lit lamps, on screen or not, as the original hands them to the rain pass. eye is the camera's
 * position. Returns the number written. */
size_t effectsFlareLights(const EffectsFlareData *data, const EffectsFlareState *state, const uint8_t *record,
                          unsigned slot, bool headlights, const float eye[3], RainLamp *out, size_t capacity);

#endif
