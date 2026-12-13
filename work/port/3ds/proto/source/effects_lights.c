/* See effects_lights.h. */
#include "effects_lights.h"

#include <math.h>
#include <string.h>

/* The original sizes and shifts sprites in its projection's w, and w is ten times the depth in world units
 * (near plane 0.1): the w column of the view-projection at 0x8c1ac58c has length 10.0 in retail race RAM,
 * and its x and y columns fit a 480 pixel focal length with that scale. */
#define W_PER_UNIT 10.0f

/* The original's quad is square in screen pixels (one half side for x and y), but its lens has 480 pixels of
 * focal length across and 480 * 0.9 down ([0x8c10a01c], evidence/V7-camera-projection-and-mirror.md), and
 * camRaceProjection keeps both fields of view. So in the world the quad is taller than wide by 1 / 0.9. */
#define LENS_VERTICAL 0.9f

/* Day 0x8c048894, night 0x8c048b1c. Ranges are 3D camera-to-light distances in world units. */
static const float DAY_RANGE_SQUARED = 40000.0f, DAY_HALF = 4.0f / W_PER_UNIT;     /* 4 * focal / w pixels */
static const float NIGHT_RANGE_SQUARED = 10000.0f, NIGHT_HALF = 8.0f / W_PER_UNIT; /* 8 * focal / w pixels */
static const float NIGHT_PULL = 10.0f / W_PER_UNIT; /* float at 0x8c112308: depth value is 1/(w - 10) */
static const float NIGHT_FADE = 2.55f;      /* colour = 255 - trunc(distance * 2.55) */
static const uint8_t DAY_GREY = 0x80;       /* 0xff808080 */

static const unsigned FLOATS[EFFECTS_LIGHTS_LISTS] = {6, 6, 12, 6};

bool effectsLightsParse(EffectsLights *out, const void *data, size_t size)
{
    const uint8_t *bytes = data;
    uint32_t count[EFFECTS_LIGHTS_LISTS];
    memset(out, 0, sizeof *out);
    if (!data || ((uintptr_t)data & 3) || size < 4 + sizeof count || memcmp(bytes, "LGT1", 4)) return false;
    memcpy(count, bytes + 4, sizeof count);
    size_t at = 4 + sizeof count;
    EffectsLights lights = {0};
    for (int i = 0; i < EFFECTS_LIGHTS_LISTS; i++) {
        if (count[i] > EFFECTS_LIGHTS_MAX) return false;
        const size_t length = (size_t)count[i] * FLOATS[i] * sizeof(float);
        if (length > size - at) return false;
        lights.count[i] = count[i];
        lights.list[i] = (const float *)(const void *)(bytes + at);
        at += length;
    }
    if (at != size) return false;
    *out = lights;
    return true;
}

uint32_t effectsLightsCount(const EffectsLights *lights, bool night)
{
    return lights->count[EFFECTS_LIGHTS_A] + (night ? lights->count[EFFECTS_LIGHTS_D] : 0);
}

/* The original's corners: texture u 0 is on the screen's right, source v 0 at the top (the pack's textures
 * are drawn with v = 1 - source v). */
static void sprite(EffectVertex *out, const float centre[3], const EffectsLightCamera *camera, float half,
                   uint8_t grey)
{
    static const struct { int8_t right, up; } corner[6] = {
        {1, 1}, {-1, 1}, {1, -1}, {1, -1}, {-1, 1}, {-1, -1}
    };
    const float tall = camera->focalY > 0.0f ? effectsFocalX(camera) / camera->focalY : 1.0f / LENS_VERTICAL;
    for (int i = 0; i < 6; i++) {
        const float r = half * corner[i].right, u = half * tall * corner[i].up;
        out[i] = (EffectVertex){
            centre[0] + camera->right[0] * r + camera->up[0] * u,
            centre[1] + camera->right[1] * r + camera->up[1] * u,
            centre[2] + camera->right[2] * r + camera->up[2] * u,
            corner[i].right > 0 ? 0 : EFFECT_UV_ONE, corner[i].up > 0 ? EFFECT_UV_ONE : 0,
            grey, grey, grey, 255
        };
    }
}

/* In a view with a rectangle of its own: is a square of this world half side around centre wholly outside? */
static bool outsideView(const EffectsLightCamera *camera, const float centre[3], float half)
{
    if (!(camera->halfWidth > 0.0f)) return false;
    float x, y, z;
    effectsScreenProject(camera, centre, &x, &y, &z);
    if (!(z > 0.0f)) return true;
    const float side = half * effectsFocalX(camera) / z;
    return fabsf(x) - side > camera->halfWidth || fabsf(y) - side > camera->halfHeight;
}

size_t effectsLightsBuild(const EffectsLights *lights, bool night, const EffectsLightCamera *camera,
                          uint32_t *next, EffectVertex *out, size_t capacity)
{
    const uint32_t first = lights->count[EFFECTS_LIGHTS_A], total = effectsLightsCount(lights, night);
    size_t used = 0;
    for (; *next < total && used + 6 <= capacity; ++*next) {
        const float *p = *next < first ? lights->list[EFFECTS_LIGHTS_A] + 6 * (size_t)*next
                                       : lights->list[EFFECTS_LIGHTS_D] + 6 * (size_t)(*next - first);
        const float d[3] = {p[0] - camera->eye[0], p[1] - camera->eye[1], p[2] - camera->eye[2]};
        const float squared = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        if (!(squared <= (night ? NIGHT_RANGE_SQUARED : DAY_RANGE_SQUARED))) continue; /* also rejects NaN */
        const float depth = d[0] * camera->forward[0] + d[1] * camera->forward[1] + d[2] * camera->forward[2];
        if (!night) {
            if (depth <= camera->nearDepth || outsideView(camera, p, DAY_HALF)) continue;
            sprite(out + used, p, camera, DAY_HALF, DAY_GREY);
        } else {
            /* Nearer than the pull, the original submits a negative depth value; INF: the PowerVR depth
             * test then rejects it, so nothing is drawn. */
            if (depth <= NIGHT_PULL) continue;
            /* All four colour bytes hold the fade; with src ONE, dst ONE only the RGB matters. */
            const uint8_t grey = (uint8_t)(255 - (int)(sqrtf(squared) * NIGHT_FADE));
            if (!grey) continue; /* adds nothing */
            /* The original keeps the screen position and size and moves only the depth 1 unit nearer:
             * the same picture is a smaller square on the line to the eye. */
            float pulled = depth - NIGHT_PULL;
            if (pulled < camera->nearDepth * 1.01f) pulled = camera->nearDepth * 1.01f;
            const float scale = pulled / depth;
            const float centre[3] = {camera->eye[0] + d[0] * scale, camera->eye[1] + d[1] * scale,
                                     camera->eye[2] + d[2] * scale};
            if (outsideView(camera, centre, NIGHT_HALF * scale)) continue;
            sprite(out + used, centre, camera, NIGHT_HALF * scale, grey);
        }
        used += 6;
    }
    return used;
}

/* Bar glows, 0x8c048e98: a capsule drawn on the screen between the two projected ends, as wide as a sprite
 * of half side 8 * focal / w at the ends' mean w, all of it at one depth 10 w nearer. */
static const float BAR_RANGE_SQUARED = 40000.0f; /* measured to the first end only */
static const float BAR_HALF = 8.0f / W_PER_UNIT;
static const float BAR_FADE = 1.275f;            /* colour = 255 - trunc(distance * 1.275) */

static bool offScreen(const EffectsLightCamera *camera, float x, float y)
{
    const float w = camera->halfWidth > 0.0f ? camera->halfWidth : 320.0f;
    const float h = camera->halfHeight > 0.0f ? camera->halfHeight : 240.0f;
    return x < -w || x > w || y < -h || y > h;
}

/* One quad of the capsule from cross-section p to cross-section q; (ax, ay) is the half width along the bar.
 * The original drops a quad whose four corners are all off its screen, on whichever sides. */
static size_t barQuad(EffectVertex *out, const EffectsLightCamera *camera, const float p[2], const float q[2],
                      float ax, float ay, float depth, float v0, float v1, uint8_t grey)
{
    const float x[4] = {p[0] + ay, p[0] - ay, q[0] + ay, q[0] - ay};
    const float y[4] = {p[1] - ax, p[1] + ax, q[1] - ax, q[1] + ax};
    if (offScreen(camera, x[0], y[0]) && offScreen(camera, x[1], y[1]) && offScreen(camera, x[2], y[2]) &&
        offScreen(camera, x[3], y[3]))
        return 0;
    static const uint8_t order[6] = {0, 1, 2, 2, 1, 3};
    for (int i = 0; i < 6; i++) {
        const int c = order[i];
        out[i] = effectsScreenVertex(camera, x[c], y[c], depth);
        out[i].u = (c & 1) ? EFFECT_UV_ONE : 0;
        out[i].v = (int16_t)((1.0f - ((c & 2) ? v1 : v0)) * EFFECT_UV_ONE);
        out[i].r = out[i].g = out[i].b = grey;
    }
    return 6;
}

size_t effectsLightsBuildBars(const EffectsLights *lights, const EffectsLightCamera *camera, uint32_t *next,
                              EffectVertex *out, size_t capacity)
{
    size_t used = 0;
    for (; *next < lights->count[EFFECTS_LIGHTS_B] && used + 18 <= capacity; ++*next) {
        const float *p = lights->list[EFFECTS_LIGHTS_B] + 6 * (size_t)*next;
        const float d[3] = {p[0] - camera->eye[0], p[1] - camera->eye[1], p[2] - camera->eye[2]};
        const float squared = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        if (!(squared < BAR_RANGE_SQUARED)) continue;
        float a[2], b[2], za, zb;
        effectsScreenProject(camera, p, &a[0], &a[1], &za);
        effectsScreenProject(camera, p + 3, &b[0], &b[1], &zb);
        if (!(za > 0.0f && zb > 0.0f)) continue;
        const float inverse = 0.5f / za + 0.5f / zb; /* the mean of the ends' 1/w */
        const float depth = 1.0f / inverse - NIGHT_PULL;
        if (!(depth > camera->nearDepth)) continue;
        const uint8_t grey = (uint8_t)(255 - (int)(sqrtf(squared) * BAR_FADE));
        if (!grey) continue;
        const float half = BAR_HALF * effectsFocalX(camera) * inverse;
        const float dx = b[0] - a[0], dy = b[1] - a[1], length = sqrtf(dx * dx + dy * dy);
        const float ax = length > 0.1f ? dx * (half / length) : half;
        const float ay = length > 0.1f ? dy * (half / length) : 0.0f;
        const float before[2] = {a[0] - ax, a[1] - ay}, after[2] = {b[0] + ax, b[1] + ay};
        /* the texture's two halves are the end caps; its middle row is stretched along the bar */
        used += barQuad(out + used, camera, before, a, ax, ay, depth, 0.0f, 0.5f, grey);
        used += barQuad(out + used, camera, b, after, ax, ay, depth, 0.5f, 1.0f, grey);
        used += barQuad(out + used, camera, a, b, ax, ay, depth, 0.5f, 0.5f, grey);
    }
    return used;
}

/* Beacons, 0x8c04951c: a red sprite at each of the four corners, as strong as the corner faces the camera
 * from the record's centre, to the power 64. */
static const float BEACON_RANGE_SQUARED = 90000.0f;
static const float BEACON_HALF = 12.0f / W_PER_UNIT; /* 1.5 * 8 * focal / w pixels */
static const float BEACON_FADE = 0.85f;

size_t effectsLightsBuildBeacons(const EffectsLights *lights, const EffectsLightCamera *camera, uint32_t *next,
                                 EffectVertex *out, size_t capacity)
{
    size_t used = 0;
    for (; *next < lights->count[EFFECTS_LIGHTS_C] && used + 24 <= capacity; ++*next) {
        const float *p = lights->list[EFFECTS_LIGHTS_C] + 12 * (size_t)*next;
        float centre[3], d[3];
        for (int i = 0; i < 3; i++) {
            centre[i] = (p[i] + p[3 + i] + p[6 + i] + p[9 + i]) * 0.25f;
            d[i] = centre[i] - camera->eye[i];
        }
        const float squared = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        if (!(squared <= BEACON_RANGE_SQUARED && squared > 0.0f)) continue;
        /* The original's defect, kept: it takes the square root of "the distance" again at every corner that
         * faces the camera, so the second such corner fades by the fourth root, and so on (oracle). */
        float distance = squared;
        for (int corner = 0; corner < 4; corner++) {
            const float *c = p + 3 * corner;
            const float o[3] = {centre[0] - c[0], centre[1] - c[1], centre[2] - c[2]};
            const float length = sqrtf((o[0] * o[0] + o[1] * o[1] + o[2] * o[2]) * squared);
            float facing = length > 0.0f ? (o[0] * d[0] + o[1] * d[1] + o[2] * d[2]) / length : 0.0f;
            if (!(facing > 0.0f)) continue;
            for (int i = 0; i < 6; i++) facing *= facing;
            distance = sqrtf(distance);
            float x, y, z;
            effectsScreenProject(camera, c, &x, &y, &z);
            const float depth = z - NIGHT_PULL;
            if (!(depth > camera->nearDepth)) continue;
            const float half = BEACON_HALF * effectsFocalX(camera) / z * facing;
            if (!(half > 0.05f)) continue; /* under a tenth of an original pixel: nothing to see */
            if (camera->halfWidth > 0.0f &&
                (fabsf(x) - half > camera->halfWidth || fabsf(y) - half > camera->halfHeight))
                continue;
            const int level = 255 - (int)(distance * BEACON_FADE);
            if (level <= 0) continue;
            static const struct { int8_t right, up; } shape[6] = {
                {1, 1}, {-1, 1}, {1, -1}, {1, -1}, {-1, 1}, {-1, -1}
            };
            for (int i = 0; i < 6; i++) {
                EffectVertex *v = &out[used++];
                *v = effectsScreenVertex(camera, x + half * shape[i].right, y - half * shape[i].up, depth);
                v->u = shape[i].right > 0 ? 0 : EFFECT_UV_ONE;
                v->v = shape[i].up > 0 ? EFFECT_UV_ONE : 0;
                v->r = (uint8_t)level;
            }
        }
    }
    return used;
}
