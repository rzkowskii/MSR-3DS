/* See effects_lights_draw.h. Blend: night preset 3 (translucent, src ONE dst ONE, no fog), day preset 4
 * (punch-through, table fog). The night texture is packed without alpha, so EFFECT_BLEND_ADD (src * a +
 * dst, a = 1) is the original's ONE/ONE. */
#include "effects_lights_draw.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "diag.h"
#include "effects_draw.h"
#include "render_vram.h"
#include "effects_lights.h"

enum { SPRITES_PER_DRAW = 128 };

static const float NEAR_DEPTH = 0.1f; /* matches RENDER_NEAR (original 0x3dcccccd) */

static void *image;
static EffectsLights lights;
static EffectTexture texture, barTexture;
static bool atNight;
static float lensFocalX, lensFocalY;
static EffectVertex vertices[6 * SPRITES_PER_DRAW];

bool effectsLightsLoad(const char *circuitRoot, bool night)
{
    effectsLightsUnload();
    atNight = night;
    const char *variant = night ? "night" : "day";
    char path[256];
    int n = snprintf(path, sizeof path, "%seffects/lights_%s.bin", circuitRoot, variant);
    if (n < 0 || (size_t)n >= sizeof path) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    long size = -1;
    if (!fseek(f, 0, SEEK_END)) size = ftell(f);
    /* four lists of EFFECTS_LIGHTS_MAX records of at most 48 bytes */
    bool ok = size > 0 && size <= 20 + 4L * 48 * EFFECTS_LIGHTS_MAX && !fseek(f, 0, SEEK_SET);
    if (ok) {
        image = malloc((size_t)size);
        ok = image && fread(image, 1, (size_t)size, f) == (size_t)size &&
             effectsLightsParse(&lights, image, (size_t)size);
    }
    fclose(f);
    if (ok) {
        /* Each list needs its own texture; a pack or area without one draws the others. */
        n = snprintf(path, sizeof path, "%seffects/light_%s.tex", circuitRoot, variant);
        if (n > 0 && (size_t)n < sizeof path) effectsTextureLoad(&texture, path, false);
        n = snprintf(path, sizeof path, "%seffects/light_night_bar.tex", circuitRoot);
        if (night && n > 0 && (size_t)n < sizeof path) effectsTextureLoad(&barTexture, path, false);
        ok = (texture.ready && (effectsLightsCount(&lights, night) || (night && lights.count[EFFECTS_LIGHTS_C]))) ||
             (barTexture.ready && lights.count[EFFECTS_LIGHTS_B]);
    }
    if (ok)
        diagLog("EFFECTS lights variant=%s a=%u b=%u c=%u d=%u glow=%d bar=%d", variant,
                (unsigned)lights.count[EFFECTS_LIGHTS_A], (unsigned)lights.count[EFFECTS_LIGHTS_B],
                (unsigned)lights.count[EFFECTS_LIGHTS_C], (unsigned)lights.count[EFFECTS_LIGHTS_D],
                (int)texture.ready, (int)barTexture.ready);
    if (!ok) effectsLightsUnload();
    return ok;
}

void effectsLightsPlaceVram(void)
{
    if (texture.ready) renderVramPlace(&texture.tex);
    if (barTexture.ready) renderVramPlace(&barTexture.tex);
}

void effectsLightsUnload(void)
{
    effectsTextureFree(&texture);
    effectsTextureFree(&barTexture);
    free(image);
    image = NULL;
    lights = (EffectsLights){0};
    lensFocalX = lensFocalY = 0.0f;
}

void effectsLightsSetLens(float focalX, float focalY)
{
    lensFocalX = isfinite(focalX) && focalX > 0.0f ? focalX : 0.0f;
    lensFocalY = isfinite(focalY) && focalY > 0.0f ? focalY : 0.0f;
}

void effectsLightsDraw(const C3D_Mtx *view, const float eye[3], bool sceneFog, bool mirror)
{
    if (!image) return;
    /* The look-at matrix's rows are the camera's right, up and backward axes. */
    EffectsLightCamera camera = {
        .eye = {eye[0], eye[1], eye[2]},
        .right = {view->r[0].x, view->r[0].y, view->r[0].z},
        .up = {view->r[1].x, view->r[1].y, view->r[1].z},
        .forward = {-view->r[2].x, -view->r[2].y, -view->r[2].z},
        .nearDepth = NEAR_DEPTH,
    };
    if (mirror) { /* view is the unreversed mirror camera; the screen's right is its left */
        for (int i = 0; i < 3; i++) camera.right[i] = -camera.right[i];
        camera.focalX = camera.focalY = EFFECTS_MIRROR_FOCAL;
        camera.halfWidth = EFFECTS_MIRROR_HALF_WIDTH;
        camera.halfHeight = EFFECTS_MIRROR_HALF_HEIGHT;
    } else if (lensFocalX > 0.0f && lensFocalY > 0.0f) {
        camera.focalX = lensFocalX;
        camera.focalY = lensFocalY;
    }
    const uint32_t total = texture.ready ? effectsLightsCount(&lights, atNight) : 0;
    for (uint32_t next = 0; next < total;) {
        const size_t count = effectsLightsBuild(&lights, atNight, &camera, &next, vertices, 6 * SPRITES_PER_DRAW);
        if (!count) continue;
        if (!effectsDrawTriangles(vertices, (unsigned)count, &texture,
                                  atNight ? EFFECT_BLEND_ADD : EFFECT_BLEND_OPAQUE, !atNight,
                                  !atNight && sceneFog))
            return; /* the frame's effect buffer is full */
    }
    if (!atNight) return;
    for (uint32_t next = 0; barTexture.ready && next < lights.count[EFFECTS_LIGHTS_B];) {
        const size_t count = effectsLightsBuildBars(&lights, &camera, &next, vertices, 6 * SPRITES_PER_DRAW);
        if (count && !effectsDrawTriangles(vertices, (unsigned)count, &barTexture, EFFECT_BLEND_ADD, false, false))
            return;
    }
    for (uint32_t next = 0; texture.ready && next < lights.count[EFFECTS_LIGHTS_C];) {
        const size_t count = effectsLightsBuildBeacons(&lights, &camera, &next, vertices, 6 * SPRITES_PER_DRAW);
        if (count && !effectsDrawTriangles(vertices, (unsigned)count, &texture, EFFECT_BLEND_ADD, false, false))
            return;
    }
}
