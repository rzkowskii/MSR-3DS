/* See effects_shadow_skid.h. Blend preset 5 for shadows and skid marks (0x8c029cc8, TSP 0x0c91a4c0):
 * road x (1 - texture x vertex colour), no fog, bilinear, clamp. The 3DS uses a black alpha mask. Preset 3 for headlight road beams
 * (0x8c0d0e18): translucent additive ONE/ONE, no fog, depth write off. */
#include "effects_shadow_skid.h"

#include <stdio.h>
#include <string.h>
#include "effects_draw.h"
#include "render_vram.h"
#include "effects_skid.h"
#include "shadow_car.h"

static EffectTexture shadowTexture, treadTexture, beamTexture;
static bool loaded, beamLoaded;
static Skid skid;
static ShadowCorner corners[SHADOW_CAR_CORNERS];
static SkidMesh marks;
/* effectsDraw copies each list before the next decal reuses this scratch space. */
static union {
    EffectVertex vertices[SHADOW_CAR_CORNERS];
    uint16_t clipped[SKID_CORNERS];
} scratch;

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
        shadowTexture.trace = FX_SHADOW;
        treadTexture.trace = FX_TREAD;
        beamTexture.trace = FX_BEAM;
    }
    effectsShadowSkidReset();
    return loaded;
}

void effectsShadowSkidPlaceVram(bool night)
{
    if (loaded) {
        renderVramPlace(&shadowTexture.tex);
        renderVramPlace(&treadTexture.tex);
    }
    if (night && beamLoaded) renderVramPlace(&beamTexture.tex);
}

void effectsShadowSkidUnload(void)
{
    effectsTextureFree(&shadowTexture);
    effectsTextureFree(&treadTexture);
    effectsTextureFree(&beamTexture);
    loaded = beamLoaded = false;
}

void effectsShadowSkidReset(void)
{
    skidReset(&skid);
    skidMeshBuild(&marks, &skid);
}

void effectsShadowSkidReleaseCar(unsigned car) { skidReleaseCar(&skid, car); }

void effectsShadowSkidTick(const uint8_t *const records[], unsigned count, float cameraX)
{
    /* Rebuild in the simulation step while the previous frame may still
     * be drawing. The GPU only reads the separate per-view copies. */
    if (loaded && skidTick(&skid, records, count, cameraX)) skidMeshBuild(&marks, &skid);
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
    shadowCarVertices(corners, count, skidFogFade(body + 12, camera, fog, tvCamera ? 1 : 0), scratch.vertices);
    effectsDrawTriangles(scratch.vertices, (unsigned)count, &shadowTexture, EFFECT_BLEND_DARKEN, false, false);
}

void effectsBeamDraw(const VehicleGroundGrid *ground, const uint8_t *record, const float lamp[3], bool viewed)
{
    if (!beamLoaded || !record || !lamp) return;
    float body[16];
    memcpy(body, record, sizeof body);
    const size_t count = shadowCarBeamProject(ground, body, lamp, viewed, corners, SHADOW_CAR_CORNERS);
    if (!count) return;
    shadowCarBeamVertices(corners, count, scratch.vertices);
    effectsDrawTriangles(scratch.vertices, (unsigned)count, &beamTexture, EFFECT_BLEND_ADD, false, false);
}

void effectsSkidDraw(const float camera[3], int fog, bool tvCamera, float reach)
{
    if (!loaded) return;
    const float limit = reach > 0.0f ? reach + 5.0f : 0.0f;
    const unsigned count = skidMeshView(&marks, &skid, camera, fog, tvCamera, limit, scratch.clipped);
    if (count) effectsDrawIndexedMask(marks.vertices, marks.count, limit ? scratch.clipped : marks.indices,
                                      count, &treadTexture);
}
