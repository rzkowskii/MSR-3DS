/* See prop_scenery_draw.h. Draw states come from each texture's header template built by 0x8c029cc8,
 * assigned by 0x8c02b830/0x8c02b88c from the pixel format at upload (RGB565 preset 1, ARGB1555 with clear
 * texels preset 4, ARGB4444 preset 2), with PLANE's setup overriding PlaneTrail to preset 3 (0x8c02be44).
 * 0x8c093bb4 -> 0x8c0944cc submits strips with the material's header and vertex colours verbatim.
 * Evidence: qa/evidence/E-V6-draw-state.md, receipt qa/evidence/receipts/E-V6-draw-state.json. */
#include "prop_scenery_draw.h"
#include <stdio.h>
#include <stdlib.h>
#include "effects_draw.h"
#include "prop_scenery.h"

enum { TEX_TRAIN0, TEX_TRAIN1, TEX_PLANE, TEX_TRAIL, TEX_BIRD, TEX_CLOCK, TEX_COUNT };
enum { FILE_MAX = 32768, SCRATCH = 2400 };

static PropScenery *scene;
static EffectVertex *scratch;
static EffectTexture textures[TEX_COUNT];
static bool clockSet;
static int clockTime[3];

void propSceneryUnload(void)
{
    for (int i = 0; i < TEX_COUNT; i++) effectsTextureFree(&textures[i]);
    free(scene);
    free(scratch);
    scene = NULL;
    scratch = NULL;
    clockSet = false;
}

static void loadTexture(const char *root, int slot, const char *name)
{
    char path[256];
    const int n = snprintf(path, sizeof path, "%seffects/%s.tex", root, name);
    /* The templates of presets 1 to 4 do not clamp U or V. */
    if (n > 0 && (size_t)n < sizeof path) effectsTextureLoad(&textures[slot], path, true);
}

bool propSceneryLoad(const char *packRoot, bool night, int cars)
{
    char path[256];
    propSceneryUnload();
    const int n = snprintf(path, sizeof path, "%seffects/scenery.bin", packRoot);
    if (n <= 0 || (size_t)n >= sizeof path) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    uint8_t *data = malloc(FILE_MAX);
    const size_t size = data ? fread(data, 1, FILE_MAX, f) : 0;
    fclose(f);
    scene = malloc(sizeof *scene);
    scratch = malloc(SCRATCH * sizeof *scratch);
    const bool ok = scene && scratch && size && size < FILE_MAX && propSceneryParse(scene, data, size);
    free(data);
    if (!ok) {
        propSceneryUnload();
        return false;
    }
    propSceneryStart(scene, night, cars);
    if (scene->trains) {
        loadTexture(packRoot, TEX_TRAIN0, night ? "scenery_train0_night" : "scenery_train0_day");
        loadTexture(packRoot, TEX_TRAIN1, night ? "scenery_train1_night" : "scenery_train1_day");
    }
    if (scene->planes) {
        loadTexture(packRoot, TEX_PLANE, night ? "scenery_plane_night" : "scenery_plane_day");
        if (!night) loadTexture(packRoot, TEX_TRAIL, "scenery_planetrail");
    }
    if (scene->flocks) loadTexture(packRoot, TEX_BIRD, "scenery_bird");
    if (scene->clocks) loadTexture(packRoot, TEX_CLOCK, night ? "scenery_clockhand_night" : "scenery_clockhand_day");
    return true;
}

void propSceneryClock(int hour, int minute, int second)
{
    clockTime[0] = hour;
    clockTime[1] = minute;
    clockTime[2] = second;
    clockSet = true;
}

void propSceneryReset(void)
{
    if (scene) propSceneryRestart(scene);
}

void propSceneryTick(void)
{
    if (scene) propSceneryStep(scene);
}

static void submit(unsigned count, int slot, EffectBlend blend, bool depthWrite, bool fog)
{
    /* Skip parts whose texture is absent rather than drawing untextured quads. */
    if (count && textures[slot].ready)
        effectsDrawTriangles(scratch, count, &textures[slot], blend, depthWrite, fog);
}

void propSceneryDraw(const float eye[3], float farLimit, float clipFar, bool sceneFog)
{
    if (!scene) return;
    /* Train: preset 1 (opaque, depth write, table fog). 0x8c0944cc submits stored vertex colours
     * (0xcdcdcdcd) verbatim with no relighting. */
    for (unsigned m = 0; m < 2; m++)
        submit(propSceneryTrainVerts(scene, eye, farLimit, m, scratch, SCRATCH), m ? TEX_TRAIN1 : TEX_TRAIN0,
               EFFECT_BLEND_OPAQUE, true, sceneFog);
    /* Clock hands: preset 4, punch-through with table fog. */
    if (clockSet)
        submit(propSceneryClockVerts(scene, eye, farLimit, clockTime[0], clockTime[1], clockTime[2], scratch, SCRATCH),
               TEX_CLOCK, EFFECT_BLEND_OPAQUE, true, sceneFog);
    /* Birds: preset 2, translucent src alpha with table fog. */
    submit(propSceneryBirdVerts(scene, eye, farLimit, scratch, SCRATCH), TEX_BIRD, EFFECT_BLEND_ALPHA, false, sceneFog);
    for (unsigned i = 0; i < scene->planes; i++) {
        EffectVertex quad[PROP_PLANE_QUAD];
        unsigned trail;
        /* The pull-in to 0.98 of the far plane preserves PICA200 depth precision while standing in for
         * 0x8c04b318 multiplying far and the 0x8c092b26 far-clip terms [0x8c1ac430]/[0x8c1ac434] by 6000.
         * Since fog_race.bin fog_scale = 408 < 0.98 * 900 = 882, pulled-in planes clamp to fog entry 0
         * identically to PowerVR2 table fog at z > 408. */
        propSceneryPlaneVerts(scene, i, eye, 0.98f * clipFar, quad, scratch, &trail);
        /* Trail: preset 3, add, no fog. */
        submit(trail, TEX_TRAIL, EFFECT_BLEND_ADD, false, false);
        /* Plane: preset 2, translucent src alpha with table fog (0x8c04b318 only widens far-clipping,
         * it does not disable or rescale PowerVR2 table fog). */
        if (textures[TEX_PLANE].ready)
            effectsDrawTriangles(quad, PROP_PLANE_QUAD, &textures[TEX_PLANE], EFFECT_BLEND_ALPHA, false, sceneFog);
    }
}
