/* Scenery light sprites (the original's LIGHTS task): the area's light lists and the billboards made from
 * them. Plain code, no platform headers; effects_lights_draw.c loads the files and draws.
 *
 * Facts: qa/evidence/E5-light-and-fog.md section 9 (lists) and E14-smoke-sparks-weather.md section 6
 * (sizes in pixels, colours, blend). V2 re-read 0x8c04864c, 0x8c048894 and 0x8c048b1c for what is used here
 * and corrects E14's world sizes, which were ten times too large (its oracle replaced the camera projection;
 * see effects_lights.c; confirmed by V2-check).
 *
 * Drawn: list A by day (only areas that have a LightSpriteDay texture); by night lists A and D, the bar
 * glows of list B (0x8c048e98) and the red beacons of list C (0x8c04951c), both oracle-checked
 * (qa/evidence/V2b-lights.md). Car lamps are effects_flare.h. The searchlight task draws nothing on this
 * disc (no path of its names exists). */
#ifndef MSR_EFFECTS_LIGHTS_H
#define MSR_EFFECTS_LIGHTS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "effects_vertex.h"

enum { EFFECTS_LIGHTS_A, EFFECTS_LIGHTS_B, EFFECTS_LIGHTS_C, EFFECTS_LIGHTS_D, EFFECTS_LIGHTS_LISTS };

#define EFFECTS_LIGHTS_MAX 4096 /* records in one list; the disc's largest has 711 */

typedef struct {
    uint32_t count[EFFECTS_LIGHTS_LISTS];
    const float *list[EFFECTS_LIGHTS_LISTS]; /* the on-disc records: 6 floats, list C 12; xyz first */
} EffectsLights;

typedef struct {
    float eye[3];
    float right[3], up[3], forward[3]; /* unit axes of the view */
    float nearDepth;                   /* the projection's near plane */
    /* The view's lens in the original's pixels ([0x8c1ac408]); 0 = the one-player main view below. halfWidth
     * and halfHeight are set only for a view smaller than the screen (the rear mirror): shapes wholly outside
     * its rectangle are left out. */
    float focalX, focalY, halfWidth, halfHeight;
} EffectsLightCamera;

/* The original's screen: 640x480 with focal length 480 across and 432 down. Here x and y are measured from
 * its centre, y down, so the several screen-space shapes can be built as the original builds them. */
#define EFFECTS_SCREEN_FOCAL_X 480.0f
#define EFFECTS_SCREEN_FOCAL_Y 432.0f
/* The rear mirror, viewport 1 of a one-player race: 192x64, focal length 160, vertical scale -1
 * (0x8c01d260..0x8c01d2dc). Its camera's right axis is the negated one: the picture is shown reversed. */
#define EFFECTS_MIRROR_FOCAL 160.0f
#define EFFECTS_MIRROR_HALF_WIDTH 96.0f
#define EFFECTS_MIRROR_HALF_HEIGHT 32.0f

static inline float effectsFocalX(const EffectsLightCamera *camera)
{
    return camera->focalX > 0.0f ? camera->focalX : EFFECTS_SCREEN_FOCAL_X;
}
static inline float effectsFocalY(const EffectsLightCamera *camera)
{
    return camera->focalY > 0.0f ? camera->focalY : EFFECTS_SCREEN_FOCAL_Y;
}

/* depth is along the view axis; x and y are only meaningful when it is above zero. */
static inline void effectsScreenProject(const EffectsLightCamera *camera, const float p[3], float *x, float *y,
                                        float *depth)
{
    const float d[3] = {p[0] - camera->eye[0], p[1] - camera->eye[1], p[2] - camera->eye[2]};
    *depth = d[0] * camera->forward[0] + d[1] * camera->forward[1] + d[2] * camera->forward[2];
    const float scale = 1.0f / *depth;
    *x = effectsFocalX(camera) * scale *
         (d[0] * camera->right[0] + d[1] * camera->right[1] + d[2] * camera->right[2]);
    *y = -effectsFocalY(camera) * scale * (d[0] * camera->up[0] + d[1] * camera->up[1] + d[2] * camera->up[2]);
}

/* The world point that appears at screen (x, y) at this depth. */
static inline EffectVertex effectsScreenVertex(const EffectsLightCamera *camera, float x, float y, float depth)
{
    const float r = x * depth / effectsFocalX(camera), u = -y * depth / effectsFocalY(camera);
    EffectVertex v = {0};
    v.x = camera->eye[0] + camera->forward[0] * depth + camera->right[0] * r + camera->up[0] * u;
    v.y = camera->eye[1] + camera->forward[1] * depth + camera->right[1] * r + camera->up[1] * u;
    v.z = camera->eye[2] + camera->forward[2] * depth + camera->right[2] * r + camera->up[2] * u;
    v.a = 255;
    return v;
}

/* A lights_day.bin or lights_night.bin image (tools/lights_pack.py). data must be 4-byte aligned and must
 * stay valid while out is used. False (out cleared) for anything malformed. */
bool effectsLightsParse(EffectsLights *out, const void *data, size_t size);

/* Number of records a day or night race looks at. */
uint32_t effectsLightsCount(const EffectsLights *lights, bool night);

/* Six vertices per visible sprite into out, starting at record *next and stopping when out is full; returns
 * the vertex count and moves *next on. Call until *next reaches effectsLightsCount(). capacity >= 6. */
size_t effectsLightsBuild(const EffectsLights *lights, bool night, const EffectsLightCamera *camera,
                          uint32_t *next, EffectVertex *out, size_t capacity);

/* Night only, same calling pattern, to lights->count[EFFECTS_LIGHTS_B]: up to 18 vertices per bar (capacity
 * >= 18), texture LightGlow2. */
size_t effectsLightsBuildBars(const EffectsLights *lights, const EffectsLightCamera *camera, uint32_t *next,
                              EffectVertex *out, size_t capacity);
/* Night only, to lights->count[EFFECTS_LIGHTS_C]: up to 24 vertices per record (capacity >= 24), texture
 * LightSpriteGlow. */
size_t effectsLightsBuildBeacons(const EffectsLights *lights, const EffectsLightCamera *camera, uint32_t *next,
                                 EffectVertex *out, size_t capacity);

#endif
