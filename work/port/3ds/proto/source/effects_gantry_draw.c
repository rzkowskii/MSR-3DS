/* See effects_gantry_draw.h, qa/evidence/E13c-startline-gantry-beam.md, and qa/evidence/G-startline-gantry.md. */
#include "effects_gantry_draw.h"
#include "effects_draw.h"
#include "effects_gantry.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static EffectTexture arrowTex, backTex, scaffTex, postTex;
static EffectsGantry gantry;
static EffectVertex *postVerts;
static unsigned postVertCount;
static bool beamTexReady, postReady, nightPhase;

static bool loadTex(EffectTexture *tex, const char *root, const char *name)
{
    char path[256];
    const int n = snprintf(path, sizeof path, "%seffects/%s", root, name);
    return n > 0 && (size_t)n < sizeof path && effectsTextureLoad(tex, path, true);
}

static void freePosts(void)
{
    effectsTextureFree(&postTex);
    free(postVerts);
    postVerts = NULL;
    postVertCount = 0;
    postReady = false;
}

bool effectsGantryLoad(const char *topRoot, bool night)
{
    effectsGantryUnload();
    nightPhase = night;
    const bool arrowOk = loadTex(&arrowTex, topRoot, night ? "gantry_arrow_n.tex" : "gantry_arrow.tex");
    const bool backOk = loadTex(&backTex, topRoot, "gantry_back.tex");
    const bool scaffOk = loadTex(&scaffTex, topRoot, "gantry_scaff.tex");
    beamTexReady = arrowOk && backOk && scaffOk;
    if (!beamTexReady) {
        effectsTextureFree(&arrowTex);
        effectsTextureFree(&backTex);
        effectsTextureFree(&scaffTex);
    }
    return beamTexReady;
}

static bool readGateFile(const char *path, float a[3], float b[3])
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    uint8_t buf[80];
    const size_t got = fread(buf, 1, sizeof buf, f);
    fclose(f);
    return effectsGantryParseGate(buf, got, a, b);
}

static bool readCircuitGate(const char *circuitRoot, float a[3], float b[3])
{
    if (!circuitRoot || !circuitRoot[0]) return false;
    char path[256];
    int n = snprintf(path, sizeof path, "%sevents/time_attack.bin", circuitRoot);
    if (n > 0 && (size_t)n < sizeof path && readGateFile(path, a, b)) return true;
    n = snprintf(path, sizeof path, "%sselected_event.bin", circuitRoot);
    if (n > 0 && (size_t)n < sizeof path && readGateFile(path, a, b)) return true;
    /* Night pairs place manifest.txt under <circuit>/night/ while events/ lives in <circuit>/. */
    const size_t len = strlen(circuitRoot);
    if (len > 6 && strcmp(circuitRoot + len - 6, "night/") == 0 && len - 6 < sizeof path) {
        char base[256];
        memcpy(base, circuitRoot, len - 6);
        base[len - 6] = '\0';
        n = snprintf(path, sizeof path, "%sevents/time_attack.bin", base);
        if (n > 0 && (size_t)n < sizeof path && readGateFile(path, a, b)) return true;
        n = snprintf(path, sizeof path, "%sselected_event.bin", base);
        if (n > 0 && (size_t)n < sizeof path && readGateFile(path, a, b)) return true;
    }
    return false;
}

static bool loadPostsFromRoot(const char *root, const float a[3], const float b[3])
{
    enum { MAX_MSHM_BYTES = 32 + (GANTRY_POST_MAX_VERTS / 2) * 20 };
    char mshPath[256], texPath[256];
    int n1 = snprintf(mshPath, sizeof mshPath, "%smodels/startline.msh", root);
    int n2 = snprintf(texPath, sizeof texPath, "%stextures/startline_000.tex", root);
    if (n1 <= 0 || (size_t)n1 >= sizeof mshPath || n2 <= 0 || (size_t)n2 >= sizeof texPath) return false;
    FILE *f = fopen(mshPath, "rb");
    if (!f) return false;
    long sz = -1;
    if (!fseek(f, 0, SEEK_END)) sz = ftell(f);
    void *raw = NULL;
    bool ok = sz > 32 && sz <= MAX_MSHM_BYTES && !fseek(f, 0, SEEK_SET);
    if (ok) {
        raw = malloc((size_t)sz);
        ok = raw && fread(raw, 1, (size_t)sz, f) == (size_t)sz;
    }
    fclose(f);
    if (!ok) {
        free(raw);
        return false;
    }
    EffectVertex *verts = malloc(GANTRY_POST_MAX_VERTS * sizeof *verts);
    const size_t count = verts ? effectsGantryBuildPosts(raw, (size_t)sz, a, b, nightPhase, verts, GANTRY_POST_MAX_VERTS) : 0;
    free(raw);
    if (!count || !effectsTextureLoad(&postTex, texPath, true)) {
        free(verts);
        effectsTextureFree(&postTex);
        return false;
    }
    /* Shrink allocation to the actual post vertex count (528 verts = 10.5 KiB on all 18 disc areas). */
    EffectVertex *shrunk = realloc(verts, count * sizeof *verts);
    postVerts = shrunk ? shrunk : verts;
    postVertCount = (unsigned)count;
    postReady = true;
    return true;
}

static void preparePosts(const char *circuitRoot, const float a[3], const float b[3])
{
    freePosts();
    if (!circuitRoot || !circuitRoot[0]) return;
    if (loadPostsFromRoot(circuitRoot, a, b)) return;
    const size_t len = strlen(circuitRoot);
    if (len > 6 && strcmp(circuitRoot + len - 6, "night/") == 0 && len - 6 < 256) {
        char base[256];
        memcpy(base, circuitRoot, len - 6);
        base[len - 6] = '\0';
        (void)loadPostsFromRoot(base, a, b);
    }
}

bool effectsGantryPrepare(const char *circuitRoot, const float *gate0, const CollisionGrid *grid)
{
    gantry.ready = false;
    freePosts();
    float a[3], b[3];
    if (gate0) {
        memcpy(a, gate0, sizeof a);
        memcpy(b, gate0 + 3, sizeof b);
    } else if (!readCircuitGate(circuitRoot, a, b)) {
        return false;
    }
    float h = 0.0f;
    if (grid && collisionProbeHeight(grid, a[0], a[2], &h) && h > -5000.0f) a[1] = h;
    if (grid && collisionProbeHeight(grid, b[0], b[2], &h) && h > -5000.0f) b[1] = h;
    if (beamTexReady) (void)effectsGantryBuild(&gantry, a, b, nightPhase);
    preparePosts(circuitRoot, a, b);
    return gantry.ready || postReady;
}

void effectsGantryDraw(bool sceneFog)
{
    if (!(beamTexReady && gantry.ready) && !postReady) return;
    if (beamTexReady && gantry.ready) {
        effectsDrawSetUvScale(1.0f / (float)GANTRY_BOARD_UV_ONE);
        effectsDrawTriangles(gantry.arrowVerts, GANTRY_ARROW_VERTS, &arrowTex, EFFECT_BLEND_OPAQUE, true, sceneFog);
        effectsDrawTriangles(gantry.backVerts, GANTRY_BACK_VERTS, &backTex, EFFECT_BLEND_OPAQUE, true, sceneFog);
        effectsDrawSetUvScale(1.0f / (float)GANTRY_POLE_UV_ONE);
        effectsDrawTriangles(gantry.poleVerts, GANTRY_POLE_VERTS, &scaffTex, EFFECT_BLEND_OPAQUE, true, sceneFog);
    }
    if (postReady && postVerts && postVertCount) {
        effectsDrawSetUvScale(1.0f / (float)GANTRY_POST_UV_ONE);
        effectsDrawTriangles(postVerts, postVertCount, &postTex, EFFECT_BLEND_OPAQUE, true, sceneFog);
    }
    effectsDrawSetUvScale(1.0f / (float)EFFECT_UV_ONE);
}

void effectsGantryUnload(void)
{
    effectsTextureFree(&arrowTex);
    effectsTextureFree(&backTex);
    effectsTextureFree(&scaffTex);
    freePosts();
    memset(&gantry, 0, sizeof gantry);
    beamTexReady = false;
}
