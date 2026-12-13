/* See effects_flare.h. */
#include "effects_flare.h"

#include <math.h>
#include <string.h>

/* Car record fields the original reads. */
enum { CAR_BRAKE = 0x210, CAR_GEAR = 0x314, CAR_GROUND = 0x3d0 };

/* [0x8c54c9a0..c0], written by 0x8c0aaf34; two retail race states hold the same. */
static const float LAMP_SIZE[EFFECTS_LAMPS] = {0.9f, 0.5f, 0.09f, 0.7f};
static const uint32_t TAIL_COLOUR = 0xff800000u, BRAKE_COLOUR = 0xffff0000u, REVERSE_COLOUR = 0xffffffd7u;
static const float FADE_STEP = 0.2f;
static const float BRAKE_ON = 0.05f;

/* Lamp flags of the car file. */
static const uint32_t HEAD_DRAWN = 0x40000000u, BRAKE_DRAWN = 0x04000000u, TWO_REVERSE_LAMPS = 1u;

/* Draw sizes in original pixels, per 1/w; w is ten times the depth. */
static const float GLOW_SIDE = 21.6f / 10.0f;   /* full width of a glow of size 1, times focal / depth */
static const float STREAK_REACH = 12.0f / 10.0f;
static const float STREAK_WIDTH = 0.02f;        /* half width, in reaches */
static const float SMALLEST = 4.0f;             /* pixels: shorter streaks and smaller glows are left out */
static const float PULL = 1.0f;                 /* the depth value is 1/(w - 10) */

static float rdf(const uint8_t *p, int at) { float v; memcpy(&v, p + at, 4); return v; }
static uint32_t rdu(const uint8_t *p, int at) { uint32_t v; memcpy(&v, p + at, 4); return v; }

bool effectsFlareParseModel(EffectsFlareModel *out, const void *data, size_t size, const char *vehicleId)
{
    enum { HEADER = 4 + 4 + EFFECTS_FLARE_SLOTS * 12 + 4, ID = 24, ENTRY = ID + EFFECTS_LAMPS * 12 + 4 };
    const uint8_t *bytes = data;
    memset(out, 0, sizeof *out);
    if (!data || !vehicleId || !vehicleId[0] || strlen(vehicleId) >= ID || size < HEADER ||
        memcmp(bytes, "LMP1", 4))
        return false;
    const uint32_t cars = rdu(bytes, 4);
    if (cars > 256 || size != HEADER + (size_t)cars * ENTRY) return false;
    for (uint32_t i = 0; i < cars; i++) {
        const uint8_t *entry = bytes + HEADER + (size_t)i * ENTRY;
        if (memchr(entry, 0, ID) == NULL || strcmp((const char *)entry, vehicleId)) continue;
        EffectsFlareModel m = {0};
        memcpy(m.lamp, entry + ID, sizeof m.lamp);
        m.flags = rdu(entry, ID + EFFECTS_LAMPS * 12);
        for (int k = 0; k < EFFECTS_LAMPS; k++)
            for (int c = 0; c < 3; c++)
                if (!(fabsf(m.lamp[k][c]) < 20.0f)) return false;
        *out = m;
        return true;
    }
    return false;
}

bool effectsFlareParse(EffectsFlareData *out, const void *data, size_t size, const char *vehicleId)
{
    enum { HEADER = 4 + 4 + EFFECTS_FLARE_SLOTS * 12 + 4, ID = 24, ENTRY = ID + EFFECTS_LAMPS * 12 + 4 };
    const uint8_t *bytes = data;
    memset(out, 0, sizeof *out);
    if (!data || !vehicleId || !vehicleId[0] || strlen(vehicleId) >= ID || size < HEADER ||
        memcmp(bytes, "LMP1", 4))
        return false;
    const uint32_t cars = rdu(bytes, 4);
    if (cars > 256 || size != HEADER + (size_t)cars * ENTRY) return false;
    EffectsFlareData d = {0};
    for (int i = 0; i < EFFECTS_FLARE_SLOTS; i++) {
        d.slot[i].size = rdf(bytes, 8 + 12 * i);
        d.slot[i].aspect = rdf(bytes, 12 + 12 * i);
        d.slot[i].headColour = rdu(bytes, 16 + 12 * i);
        if (!isfinite(d.slot[i].size) || !isfinite(d.slot[i].aspect)) return false;
    }
    memcpy(d.streakTint, bytes + HEADER - 4, 3);
    if (!effectsFlareParseModel(&d.model, data, size, vehicleId)) return false;
    *out = d;
    return true;
}

/* 0x8c036310 */
static void fade(float *value, bool on)
{
    if (on) {
        if (*value < 1.0f && (*value += FADE_STEP) > 1.0f) *value = 1.0f;
    } else if (*value > 0.0f && (*value -= FADE_STEP) < 0.0f) {
        *value = 0.0f;
    }
}

void effectsFlareTick(EffectsFlareState *state, const uint8_t *record, bool headlights)
{
    fade(&state->fade[0], headlights);
    fade(&state->fade[1], rdf(record, CAR_BRAKE) > BRAKE_ON);
    fade(&state->fade[2], rdu(record, CAR_GEAR) == 0xffffffffu);
}

static uint32_t scale(uint32_t argb, float a, float b)
{
    uint32_t out = 0;
    for (int shift = 0; shift < 32; shift += 8) {
        const float channel = (float)((argb >> shift) & 255u) * a * b;
        out |= (channel >= 255.0f ? 255u : channel > 0.0f ? (uint32_t)channel : 0u) << shift;
    }
    return out;
}

typedef struct {
    const EffectsLightCamera *camera;
    EffectVertex *glow, *streak;
    size_t glowCapacity, streakCapacity, *glows, *streaks;
    RainLamp *lights; /* set: list the lit lamps instead of drawing them */
    size_t lightCapacity, lightCount;
} Output;

static void paint(EffectVertex *v, uint32_t argb)
{
    v->r = (uint8_t)(argb >> 16);
    v->g = (uint8_t)(argb >> 8);
    v->b = (uint8_t)argb;
}

/* 0x8c046550: a screen rectangle, its height the width times the car slot's aspect. */
static void glow(Output *o, float x, float y, float depth, float z, float size, float aspect, uint32_t colour)
{
    const float side = size * GLOW_SIDE * effectsFocalX(o->camera) / z;
    if (!(side > SMALLEST) || *o->glows + 6 > o->glowCapacity) return;
    /* It compares (a + r + g + b) / 4 with that of black, and on a tie draws black: nothing when added. */
    if (!(((colour >> 24) + ((colour >> 16) & 255u) + ((colour >> 8) & 255u) + (colour & 255u)) >> 2)) return;
    const float w = side * 0.5f, h = side * aspect * 0.5f;
    const float halfW = o->camera->halfWidth > 0.0f ? o->camera->halfWidth : 320.0f;
    const float halfH = o->camera->halfHeight > 0.0f ? o->camera->halfHeight : 240.0f;
    if (x - w > halfW || y - h > halfH || x + w < -halfW || y + h < -halfH) return;
    static const struct { int8_t x, y; } corner[6] = {{-1, -1}, {-1, 1}, {1, -1}, {1, -1}, {-1, 1}, {1, 1}};
    for (int i = 0; i < 6; i++) {
        EffectVertex *v = &o->glow[(*o->glows)++];
        *v = effectsScreenVertex(o->camera, x + w * corner[i].x, y + h * corner[i].y, depth);
        v->u = corner[i].x > 0 ? EFFECT_UV_ONE : 0;
        v->v = corner[i].y > 0 ? 0 : EFFECT_UV_ONE;
        paint(v, colour);
    }
}

/* 0x8c0467b8: a thin kite from the lamp to a tip, black everywhere but at the lamp. */
static void streak(Output *o, float x, float y, float depth, float dx, float dy, float half, uint32_t colour,
                   const uint8_t tint[3])
{
    const float length = sqrtf(dx * dx + dy * dy);
    if (!(length > 0.0f) || *o->streaks + 6 > o->streakCapacity) return;
    const float nx = dy * half / length, ny = -dx * half / length;
    const float px[4] = {x + nx, x, x + dx, x - nx}, py[4] = {y + ny, y, y + dy, y - ny};
    static const uint8_t order[6] = {0, 1, 2, 2, 1, 3};
    for (int i = 0; i < 6; i++) {
        const int c = order[i];
        EffectVertex *v = &o->streak[(*o->streaks)++];
        *v = effectsScreenVertex(o->camera, px[c], py[c], depth);
        if (c == 1) {
            v->r = (uint8_t)(((colour >> 16) & 255u) * tint[0] / 255u);
            v->g = (uint8_t)(((colour >> 8) & 255u) * tint[1] / 255u);
            v->b = (uint8_t)((colour & 255u) * tint[2] / 255u);
        }
    }
}

typedef struct {
    float position[3], direction; /* direction is the z of the lamp's (0, 0, +-1) */
    uint32_t colour;
    float size;
    bool on, brake;
} Lamp;

/* 0x8c047ca0 and 0x8c046978 for one lamp. */
static void lampDraw(Output *o, const EffectsFlareData *data, const uint8_t *record, unsigned slot,
                     const Lamp *lamp)
{
    float world[3], towards[3];
    for (int i = 0; i < 3; i++) {
        world[i] = rdf(record, 4 * i) * lamp->position[0] + rdf(record, 16 + 4 * i) * lamp->position[1] +
                   rdf(record, 32 + 4 * i) * lamp->position[2] + rdf(record, 48 + 4 * i);
        towards[i] = world[i] - o->camera->eye[i];
    }
    const float distance = sqrtf(towards[0] * towards[0] + towards[1] * towards[1] + towards[2] * towards[2]);
    if (!(distance > 0.0f)) return;
    /* The lamp shows only from in front of it, and the same number dims its colour and sets its size. */
    float facing = 0.0f;
    for (int i = 0; i < 3; i++) facing += rdf(record, 32 + 4 * i) * lamp->direction * towards[i];
    facing = facing / distance * lamp->size;
    if (!(facing > 0.0f)) return;
    const uint32_t colour = scale(lamp->colour, facing, 1.0f);
    if (!(colour & 0x00ffffffu) || !lamp->on) return;
    if (o->lights) { /* 0x8c0482de: the rain pass takes the dimmed colour and the facing size */
        if (o->lightCount < o->lightCapacity)
            o->lights[o->lightCount++] = (RainLamp){{world[0], world[1], world[2]}, {0.0f, 0.0f, lamp->direction},
                                                    facing, colour};
        return;
    }

    float x, y, z;
    effectsScreenProject(o->camera, world, &x, &y, &z);
    const float depth = z - PULL;
    if (!(depth > o->camera->nearDepth)) return;
    const float aspect = data->slot[slot].aspect;
    if (lamp->brake) {
        glow(o, x, y, depth, z, facing * 8.0f, aspect, colour);
        return;
    }
    glow(o, x, y, depth, z, facing, aspect, colour);
    /* Two pairs of streaks whose angles and lengths follow where the lamp is across the screen. */
    const float across = x + 320.0f, off = fabsf(x);
    const float degrees[2] = {across * 0.0703125f + 5.0f, (640.0f - across) * 0.09375f + 3.0f};
    const float lengths[2] = {facing * (0.5f + off * 0.00078125f), facing * (0.5f + (320.0f - off) * 0.0015625f)};
    const float reach = STREAK_REACH * effectsFocalX(o->camera) / z;
    for (int pair = 0; pair < 2; pair++) {
        if (!(reach * lengths[pair] > SMALLEST)) continue;
        const float angle = degrees[pair] * 0.01745329252f;
        const float dx = reach * sinf(angle) * lengths[pair], dy = reach * cosf(angle) * lengths[pair];
        const float half = reach * facing * STREAK_WIDTH;
        streak(o, x, y, depth, dx, dy, half, colour, data->streakTint);
        streak(o, x, y, depth, -dx, -dy, half, colour, data->streakTint);
    }
    glow(o, x, y, depth, z, facing * 0.5f, aspect, colour);
}

static void lampPair(Output *o, const EffectsFlareData *data, const uint8_t *record, unsigned slot, Lamp lamp,
                     bool both)
{
    lampDraw(o, data, record, slot, &lamp);
    if (!both) return;
    lamp.position[0] = -lamp.position[0];
    lampDraw(o, data, record, slot, &lamp);
}

/* 0x8c0aaf72: one car's lamp records, each drawn as it is made. slot is below EFFECTS_FLARE_SLOTS. */
static void carLamps(Output *o, const EffectsFlareData *data, const EffectsFlareState *state, const uint8_t *record,
                     unsigned slot, bool headlights)
{
    /* 0x8c0ab77c: the darker the road under the car, the stronger its lamps. */
    const uint32_t ground = rdu(record, CAR_GROUND);
    const uint32_t sum = ((ground & 255u) + ((ground >> 8) & 255u) + ((ground >> 16) & 255u) + (ground >> 24)) >> 2;
    const float level = 0.25f + 0.75f * (1.0f - (float)sum / 256.0f);
    const float size = data->slot[slot].size;
    const bool braking = rdf(record, CAR_BRAKE) >= BRAKE_ON;

#define LAMP(kind, z, argb, shown, isBrake) \
    (Lamp){{data->model.lamp[kind][0], data->model.lamp[kind][1], data->model.lamp[kind][2]}, z, argb, \
           LAMP_SIZE[kind] * size, shown, isBrake}
    if (headlights && (data->model.flags & HEAD_DRAWN))
        lampPair(o, data, record, slot,
                 LAMP(EFFECTS_LAMP_HEAD, 1.0f, scale(data->slot[slot].headColour, level, state->fade[0]), true,
                      false), true);
    if (braking && (data->model.flags & BRAKE_DRAWN))
        lampPair(o, data, record, slot,
                 LAMP(EFFECTS_LAMP_BRAKE, -1.0f, scale(BRAKE_COLOUR, level, state->fade[1]), true, true), true);
    if (headlights)
        lampPair(o, data, record, slot,
                 LAMP(EFFECTS_LAMP_TAIL, -1.0f, scale(TAIL_COLOUR, level, state->fade[0]), true, false), true);
    lampPair(o, data, record, slot,
             LAMP(EFFECTS_LAMP_REVERSE, -1.0f, scale(REVERSE_COLOUR, level, state->fade[2]), state->fade[2] > 0.0f,
                  false), (data->model.flags & TWO_REVERSE_LAMPS) != 0);
#undef LAMP
}

void effectsFlareBuild(const EffectsFlareData *data, const EffectsFlareState *state, const uint8_t *record,
                       unsigned slot, bool headlights, const EffectsLightCamera *camera, EffectVertex *glowOut,
                       size_t glowCapacity, size_t *glowCount, EffectVertex *streakOut, size_t streakCapacity,
                       size_t *streakCount)
{
    if (slot >= EFFECTS_FLARE_SLOTS) return;
    Output o = {camera, glowOut, streakOut, glowCapacity, streakCapacity, glowCount, streakCount, NULL, 0, 0};
    carLamps(&o, data, state, record, slot, headlights);
}

size_t effectsFlareLights(const EffectsFlareData *data, const EffectsFlareState *state, const uint8_t *record,
                          unsigned slot, bool headlights, const float eye[3], RainLamp *out, size_t capacity)
{
    if (slot >= EFFECTS_FLARE_SLOTS || !out) return 0;
    const EffectsLightCamera camera = {.eye = {eye[0], eye[1], eye[2]}};
    Output o = {.camera = &camera, .lights = out, .lightCapacity = capacity};
    carLamps(&o, data, state, record, slot, headlights);
    return o.lightCount;
}
