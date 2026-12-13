/* See effects_shadow_skid.h. Blend preset 5 for shadows and skid marks (0x8c029cc8, TSP 0x0c91a4c0):
 * road x (1 - texture x vertex colour), no fog, bilinear, clamp. Preset 3 for headlight road beams
 * (0x8c0d0e18): translucent additive ONE/ONE, no fog, depth write off. */
#include "effects_shadow_skid.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "effects_draw.h"
#include "effects_skid.h"
#include "shadow_car.h"

static EffectTexture shadowTexture, treadTexture, beamTexture;
static bool loaded, beamLoaded;
static Skid skid;
static ShadowCorner corners[SHADOW_CAR_CORNERS];
static EffectVertex vertices[6 * SKID_NODES]; /* every segment of the ring, as two triangles */

_Static_assert(6 * SKID_NODES >= SHADOW_CAR_CORNERS, "one scratch list serves both effects");

static bool loadOne(EffectTexture *texture, const char *root, const char *name)
{
    char path[256];
    const int n = snprintf(path, sizeof path, "%seffects/%s", root, name);
    return n > 0 && (size_t)n < sizeof path && effectsTextureLoad(texture, path, false);
}

bool effectsShadowSkidLoad(const char *packRoot)
{
    effectsShadowSkidUnload();
    loaded = loadOne(&shadowTexture, packRoot, "shadow.tex") && loadOne(&treadTexture, packRoot, "tread.tex");
    if (!loaded) {
        effectsShadowSkidUnload();
    } else {
        /* Optional so packs built before BeamTest was exported keep shadows and skid marks. */
        beamLoaded = loadOne(&beamTexture, packRoot, "beam.tex");
    }
    effectsShadowSkidReset();
    return loaded;
}

void effectsShadowSkidUnload(void)
{
    effectsTextureFree(&shadowTexture);
    effectsTextureFree(&treadTexture);
    effectsTextureFree(&beamTexture);
    loaded = beamLoaded = false;
}

void effectsShadowSkidReset(void) { skidReset(&skid); }

void effectsShadowSkidReleaseCar(unsigned car) { skidReleaseCar(&skid, car); }

void effectsShadowSkidTick(const uint8_t *const records[], unsigned count, float cameraX)
{
    if (loaded) skidTick(&skid, records, count, cameraX);
}

void effectsShadowDraw(const VehicleGroundGrid *ground, const uint8_t *record, float halfX, float halfZ,
                       const float camera[3], int fog, bool tvCamera)
{
    if (!loaded || !record) return;
    float body[16];
    memcpy(body, record, sizeof body);
    const size_t count = shadowCarProject(ground, body, halfX, halfZ, corners, SHADOW_CAR_CORNERS);
    if (!count) return;
    /* car+0x4f8, set by the CARS render 0x8c036120 (D divided by 3 when TV camera is active). */
    shadowCarVertices(corners, count, skidFogFade(body + 12, camera, fog, tvCamera ? 1 : 0), vertices);
    effectsDrawTriangles(vertices, (unsigned)count, &shadowTexture, EFFECT_BLEND_DARKEN, true, false);
}

void effectsBeamDraw(const VehicleGroundGrid *ground, const uint8_t *record, const float lamp[3], bool viewed)
{
    if (!beamLoaded || !record || !lamp) return;
    float body[16];
    memcpy(body, record, sizeof body);
    const size_t count = shadowCarBeamProject(ground, body, lamp, viewed, corners, SHADOW_CAR_CORNERS);
    if (!count) return;
    shadowCarBeamVertices(corners, count, vertices);
    effectsDrawTriangles(vertices, (unsigned)count, &beamTexture, EFFECT_BLEND_ADD, false, false);
}

/* Keeps the triangles with a corner within limit of the camera on every axis. */
static size_t withinReach(size_t count, const float camera[3], float limit)
{
    size_t kept = 0;
    for (size_t t = 0; t + 3 <= count; t += 3) {
        bool outside[3] = {true, true, true};
        for (int i = 0; i < 3; i++) {
            const EffectVertex *v = &vertices[t + i];
            outside[0] = outside[0] && fabsf(v->x - camera[0]) > limit;
            outside[1] = outside[1] && fabsf(v->y - camera[1]) > limit;
            outside[2] = outside[2] && fabsf(v->z - camera[2]) > limit;
        }
        if (outside[0] || outside[1] || outside[2]) continue;
        memmove(&vertices[kept], &vertices[t], 3 * sizeof *vertices);
        kept += 3;
    }
    return kept;
}

void effectsSkidDraw(const float camera[3], int fog, bool tvCamera, float reach)
{
    if (!loaded) return;
    size_t count = skidTriangles(&skid, camera, fog, tvCamera ? 1 : 0, vertices, 6 * SKID_NODES);
    if (reach > 0.0f) count = withinReach(count, camera, reach + 5.0f);
    if (count) effectsDrawTriangles(vertices, (unsigned)count, &treadTexture, EFFECT_BLEND_DARKEN, true, false);
}
