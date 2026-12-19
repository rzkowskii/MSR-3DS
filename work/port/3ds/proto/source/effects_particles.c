/* See effects_particles.h. Blend preset 3 for all three (TSP 0x249024c0): add, no fog, texture x vertex
 * colour. The textures are packed without alpha and the vertices carry alpha 1, so effects_draw's additive
 * blend (src*a + dst) is the original's src + dst. Depth is tested and not written. */
#include "effects_particles.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "effects_draw.h"
#include "render_vram.h"
#include "effects_rain.h"
#include "effects_smoke.h"
#include "effects_sparks.h"

enum { VERTICES = 6 * RAIN_DROPS };

_Static_assert(VERTICES >= 6 * SPRAY_SLOTS && VERTICES >= 6 * SPARK_BURSTS * SPARK_STREAKS,
               "one scratch list serves all three effects");

static EffectTexture smokeTexture[3], rainTexture;
static bool smokeLoaded, rainLoaded, nightRace, smokeEnabled = true;
static Spray spray;
static Rain rain;
static Sparks sparks;
static EffectVertex vertices[VERTICES];
static uint32_t randomState;
static int rainLevel;
static unsigned ticksSinceDraw; /* rainFrame keeps the camera motion per race tick */
static float mirrorEye[3], mirrorMotion[3]; /* the mirror camera and its motion in one race tick */
static bool mirrorSeen, mirrorThisFrame;

static bool loadOne(EffectTexture *texture, const char *root, const char *name)
{
    char path[256];
    const int n = snprintf(path, sizeof path, "%seffects/%s", root, name);
    return n > 0 && (size_t)n < sizeof path && effectsTextureLoad(texture, path, false);
}

bool effectsParticlesLoad(const char *packRoot, bool night)
{
    effectsParticlesUnload();
    nightRace = night;
    smokeLoaded = loadOne(&smokeTexture[0], packRoot, "smoke.tex") &&
                  loadOne(&smokeTexture[1], packRoot, "smoke2.tex") &&
                  loadOne(&smokeTexture[2], packRoot, "smoke3.tex");
    for (unsigned i = 0; smokeLoaded && i < 3; i++) {
        smokeTexture[i].trace = FX_SMOKE;
        C3D_Tex *tex = &smokeTexture[i].tex;
        if (tex->fmt != GPU_RGB565) continue;
        for (unsigned level = 0; level <= tex->maxLevel; level++)
            smokeFeather565(C3D_Tex2DGetImagePtr(tex, (int)level, NULL), tex->width >> level, tex->height >> level);
        C3D_TexFlush(tex);
    }
    rainLoaded = loadOne(&rainTexture, packRoot, "raindrop.tex");
    effectsParticlesReset();
    return smokeLoaded || rainLoaded;
}

void effectsParticlesPlaceVram(void)
{
    for (unsigned i = 0; smokeLoaded && i < 3; i++) renderVramPlace(&smokeTexture[i].tex);
    if (rainLoaded) renderVramPlace(&rainTexture.tex);
}

void effectsParticlesUnload(void)
{
    for (unsigned i = 0; i < 3; i++) effectsTextureFree(&smokeTexture[i]);
    effectsTextureFree(&rainTexture);
    smokeLoaded = rainLoaded = false;
}

void effectsParticlesReset(void)
{
    smokeReset(&spray, nightRace);
    rainReset(&rain);
    sparksReset(&sparks);
    randomState = 0; /* the value in the executable; what the original's state is at a race start is unknown */
    rainLevel = 0;
    ticksSinceDraw = 0;
    mirrorSeen = mirrorThisFrame = false;
}

void effectsParticlesSetSmoke(bool on) { smokeEnabled = on; }

void effectsParticlesTick(const uint8_t *const records[], unsigned count, float cameraX, int level)
{
    if (!smokeLoaded && !rainLoaded) return;
    rainLevel = level;
    ticksSinceDraw++;
    /* The original's task order: SPARKS, RAINDROPS, SPRAY. */
    sparksTick(&sparks, records, count, cameraX, &randomState);
    if (rainLoaded) rainTick(&rain, level, &randomState);
    if (smokeLoaded) smokeTick(&spray, smokeEnabled ? records : NULL, smokeEnabled ? count : 0, level, &randomState);
}

void effectsParticlesPoseRain(const EffectCamera *camera, int level)
{
    rainReset(&rain);
    randomState = 0;
    rainLevel = 0;
    ticksSinceDraw = 0;
    if (!rainLoaded || !camera || level < 2) return;
    rainLevel = level;
    rainFrame(&rain, camera, 0);
    for (int t = 0; t < 3; t++) rainTick(&rain, level, &randomState);
    ticksSinceDraw = 1;
}

bool effectsParticlesLampsWanted(void)
{
    return rainLoaded && rainLevel >= 2 && ticksSinceDraw;
}

void effectsParticlesLamps(const RainLamp *lamps, unsigned count)
{
    if (!effectsParticlesLampsWanted()) return;
    /* The original adds once per drawn frame, one per tick. Four adds already reach the 0x40 ceiling for any
     * lamp that adds 10 or more. */
    const unsigned times = ticksSinceDraw < 4 ? ticksSinceDraw : 4;
    for (unsigned i = 0; i < count; i++) rainLight(&rain, rainLevel, &lamps[i], times);
}

static void draw(size_t count, const EffectTexture *texture)
{
    if (count) effectsDrawTriangles(vertices, (unsigned)count, texture, EFFECT_BLEND_ADD, false, false);
}

void effectsParticlesDraw(const C3D_Mtx *view, C3D_FVec eye, bool attached)
{
    if (!smokeLoaded && !rainLoaded) return;
    /* Mtx_LookAt, right handed: row 0 is right, row 1 up, row 2 points back at the viewer. */
    const EffectCamera camera = {{eye.x, eye.y, eye.z},
                                 {view->r[0].x, view->r[0].y, view->r[0].z},
                                 {view->r[1].x, view->r[1].y, view->r[1].z},
                                 {-view->r[2].x, -view->r[2].y, -view->r[2].z},
                                 0.0f};
    /* SPARKS draws only while there is one view (0x8c04e8a0): none while the mirror is on screen. */
    if (EFFECTS_SPARKS_DRAW && !mirrorThisFrame) draw(sparksTriangles(&sparks, &camera, vertices, VERTICES), NULL);
    /* 0x8c04c5a8 only captures the camera when rainLevel >= 2; skip frame 0 and flyby before the first tick. */
    if (rainLoaded && rainLevel >= 2) {
        rainFrame(&rain, &camera, ticksSinceDraw);
        ticksSinceDraw = 0;
        draw(rainTriangles(&rain, rainLevel, &camera, vertices, VERTICES), &rainTexture);
    }
    for (unsigned i = 0; smokeLoaded && i < 3; i++)
        draw(smokeTriangles(&spray, i, &camera, attached ? 0 : -1, vertices, VERTICES), &smokeTexture[i]);
    if (!mirrorThisFrame) mirrorSeen = false; /* a mirror that comes back has no previous camera */
    mirrorThisFrame = false;
}

void effectsParticlesDrawMirror(const C3D_Mtx *view, C3D_FVec eye)
{
    if (!smokeLoaded && !rainLoaded) return;
    /* The screen's right is the camera's left (the picture is shown reversed); the lens has square pixels. */
    const EffectCamera camera = {{eye.x, eye.y, eye.z},
                                 {-view->r[0].x, -view->r[0].y, -view->r[0].z},
                                 {view->r[1].x, view->r[1].y, view->r[1].z},
                                 {-view->r[2].x, -view->r[2].y, -view->r[2].z},
                                 1.0f};
    const float f2 = camera.forward[0] * camera.forward[0] + camera.forward[1] * camera.forward[1] +
                     camera.forward[2] * camera.forward[2];
    const float r2 = camera.right[0] * camera.right[0] + camera.right[1] * camera.right[1] +
                     camera.right[2] * camera.right[2];
    const bool valid = f2 > 0.5f && f2 < 2.0f && r2 > 0.5f && r2 < 2.0f && isfinite(camera.eye[0]) &&
                       isfinite(camera.eye[1]) && isfinite(camera.eye[2]);
    if (valid && rainLevel >= 2) {
        if (!mirrorSeen || ticksSinceDraw)
            for (unsigned i = 0; i < 3; i++)
                mirrorMotion[i] = mirrorSeen ? (camera.eye[i] - mirrorEye[i]) / (float)ticksSinceDraw : 0.0f;
        if (!mirrorSeen || ticksSinceDraw) memcpy(mirrorEye, camera.eye, sizeof mirrorEye);
        mirrorSeen = true;
    }
    mirrorThisFrame = true;
    if (rainLoaded && rainLevel >= 2 && mirrorSeen)
        draw(rainTrianglesMoved(&rain, rainLevel, &camera, mirrorMotion, vertices, VERTICES), &rainTexture);
    for (unsigned i = 0; smokeLoaded && i < 3; i++)
        draw(smokeTriangles(&spray, i, &camera, 0, vertices, VERTICES), &smokeTexture[i]);
}
