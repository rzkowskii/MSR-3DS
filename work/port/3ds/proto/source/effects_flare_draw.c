/* See effects_flare_draw.h. The original draws the glows and streaks in the translucent list with src ONE,
 * dst ONE and no fog; the glow texture is packed without alpha, so EFFECT_BLEND_ADD is the same.
 * Each opponent slot resolves its own vehicle model from car_lamps.bin (falling back to slot 0). */
#include "effects_flare_draw.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "effects_draw.h"
#include "render_vram.h"
#include "effects_flare.h"

static const float NEAR_DEPTH = 0.1f; /* matches RENDER_NEAR (original 0x3dcccccd) */

static void *lampsImage;
static size_t lampsSize;
static EffectsFlareData data;
static EffectsFlareModel slotModels[EFFECTS_FLARE_SLOTS];
static const char *slotIdents[EFFECTS_FLARE_SLOTS];
static EffectsFlareState states[EFFECTS_FLARE_SLOTS];
static EffectTexture texture;
static bool loaded;
static float lensFocalX, lensFocalY;
static EffectVertex glows[EFFECTS_FLARE_SLOTS * EFFECTS_FLARE_GLOW_VERTICES];
static EffectVertex streaks[EFFECTS_FLARE_SLOTS * EFFECTS_FLARE_STREAK_VERTICES];

bool effectsFlareLoad(const char *topRoot, const char *vehicleId)
{
    effectsFlareUnload();
    char path[256];
    int n = snprintf(path, sizeof path, "%seffects/car_lamps.bin", topRoot);
    if (n < 0 || (size_t)n >= sizeof path) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    long size = -1;
    if (!fseek(f, 0, SEEK_END)) size = ftell(f);
    bool ok = size > 0 && size <= 64 * 1024 && !fseek(f, 0, SEEK_SET);
    if (ok) {
        lampsImage = malloc((size_t)size);
        ok = lampsImage && fread(lampsImage, 1, (size_t)size, f) == (size_t)size &&
             effectsFlareParse(&data, lampsImage, (size_t)size, vehicleId);
        if (ok) lampsSize = (size_t)size;
    }
    fclose(f);
    if (ok) {
        n = snprintf(path, sizeof path, "%seffects/flare.tex", topRoot);
        ok = n > 0 && (size_t)n < sizeof path && effectsTextureLoad(&texture, path, false);
    }
    if (ok) {
        for (unsigned i = 0; i < EFFECTS_FLARE_SLOTS; i++) {
            slotModels[i] = data.model;
            slotIdents[i] = NULL;
        }
        loaded = true;
    } else {
        effectsFlareUnload();
    }
    return loaded;
}

void effectsFlarePlaceVram(void)
{
    if (texture.ready) renderVramPlace(&texture.tex);
}

void effectsFlareUnload(void)
{
    effectsTextureFree(&texture);
    free(lampsImage);
    lampsImage = NULL;
    lampsSize = 0;
    memset(slotIdents, 0, sizeof slotIdents);
    effectsFlareReset();
    loaded = false;
    lensFocalX = lensFocalY = 0.0f;
}

void effectsFlareReset(void)
{
    memset(states, 0, sizeof states);
}

void effectsFlareSetSlot(unsigned slot, const char *vehicleId)
{
    if (!loaded || slot == 0 || slot >= EFFECTS_FLARE_SLOTS || !vehicleId || !vehicleId[0]) return;
    if (slotIdents[slot] == vehicleId) return;
    slotIdents[slot] = vehicleId;
    EffectsFlareModel model;
    if (lampsImage && effectsFlareParseModel(&model, lampsImage, lampsSize, vehicleId))
        slotModels[slot] = model;
    else
        slotModels[slot] = data.model;
}

bool effectsFlareHeadLamp(unsigned slot, float out[3])
{
    if (!loaded || slot >= EFFECTS_FLARE_SLOTS || !out) return false;
    memcpy(out, slotModels[slot].lamp[EFFECTS_LAMP_HEAD], 3 * sizeof(float));
    return true;
}

void effectsFlareSetLens(float focalX, float focalY)
{
    lensFocalX = isfinite(focalX) && focalX > 0.0f ? focalX : 0.0f;
    lensFocalY = isfinite(focalY) && focalY > 0.0f ? focalY : 0.0f;
}

void effectsFlareTickCars(const uint8_t *const records[], unsigned count, bool headlights)
{
    for (unsigned i = 0; loaded && i < count && i < EFFECTS_FLARE_SLOTS; i++)
        if (records[i]) effectsFlareTick(&states[i], records[i], headlights);
}

void effectsFlareDraw(const C3D_Mtx *view, const float eye[3], const uint8_t *const records[], unsigned count,
                      bool headlights, bool mirror)
{
    if (!loaded) return;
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
    EffectsFlareData slotData = data;
    /* Additive and depth read-only: all streaks can precede all glows. Keep a
     * full slot free per call even when a nearer car uses every lamp. */
    size_t allGlows = 0, allStreaks = 0;
    for (unsigned i = 0; i < count && i < EFFECTS_FLARE_SLOTS; i++) {
        if (!records[i]) continue;
        slotData.model = slotModels[i];
        size_t glowCount = 0, streakCount = 0;
        effectsFlareBuild(&slotData, &states[i], records[i], i, headlights, &camera, glows + allGlows,
                          EFFECTS_FLARE_GLOW_VERTICES, &glowCount, streaks + allStreaks,
                          EFFECTS_FLARE_STREAK_VERTICES, &streakCount);
        allGlows += glowCount;
        allStreaks += streakCount;
    }
    if (allStreaks) effectsDrawTriangles(streaks, (unsigned)allStreaks, NULL, EFFECT_BLEND_ADD, false, false);
    if (allGlows) effectsDrawTriangles(glows, (unsigned)allGlows, &texture, EFFECT_BLEND_ADD, false, false);
}

unsigned effectsFlareRainLamps(const float eye[3], const uint8_t *const records[], unsigned count, bool headlights,
                               RainLamp *out, unsigned capacity)
{
    size_t n = 0;
    EffectsFlareData slotData = data;
    for (unsigned i = 0; loaded && i < count && i < EFFECTS_FLARE_SLOTS; i++) {
        if (!records[i]) continue;
        slotData.model = slotModels[i];
        n += effectsFlareLights(&slotData, &states[i], records[i], i, headlights, eye, out + n, capacity - n);
    }
    return (unsigned)n;
}
