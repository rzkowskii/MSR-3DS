#include "effects_draw.h"
#include "render_lens.h"
#include <stdio.h>
#include <string.h>

enum {
    /* One view's worst case (qa/evidence/V2-mirror-effects.md). A successful
     * C3D_FrameBegin has already retired the previous queue, just as for
     * the city's index lists. Mirror and main still need separate space. */
    EFFECT_VIEW_VERTICES = 16384
};

static EffectVertex *buffer;
static unsigned used, limit, views;
static unsigned viewStart, peakFirst, peakSecond, refused;
static bool second;
static unsigned roadCorners[FX_ROAD_COUNT];
static bool open, fogWasOn;
static int uvLoc;

/* Members of a run are adjacent in the frame buffer. Bind its material once,
 * then submit the complete run before changing any shader or blend state. */
static unsigned runCount;
static const EffectTexture *runTexture;
static EffectBlend runBlend;
static bool runDepthWrite;

static void submitRun(void)
{
    if (runCount) C3D_DrawArrays(GPU_TRIANGLES, 0, (int)runCount);
    runCount = 0;
}

typedef struct {
    char magic[4];
    uint16_t version, format, width, height, bpp, tiling;
    uint32_t length, crc;
} EffectTexf;

static bool side(unsigned n) { return n >= 8 && n <= 512 && !(n & (n - 1)); }

bool effectsTextureLoad(EffectTexture *out, const char *path, bool repeat)
{
    EffectTexf h;
    effectsTextureFree(out);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    bool ok = fread(&h, sizeof h, 1, f) == 1 && !memcmp(h.magic, "TEXF", 4) && h.bpp == 2 &&
              h.tiling == 1 && (h.format == 2 || h.format == 3 || h.format == 4) && side(h.width) && side(h.height);
    const bool mipmapped = ok && h.version == 2;
    if (ok) {
        if (mipmapped ? (h.width != h.height || h.width < 16) : (h.version != 1)) {
            ok = false;
        } else {
            const u32 baseBytes = (u32)h.width * h.height * 2;
            const u32 expected = mipmapped
                ? C3D_TexCalcTotalSize(baseBytes, C3D_TexCalcMaxLevel(h.width, h.height)) : baseBytes;
            ok = h.length == expected;
        }
    }
    if (ok) {
        const GPU_TEXCOLOR format = h.format == 4 ? GPU_RGBA5551 : h.format == 2 ? GPU_RGBA4 : GPU_RGB565;
        ok = mipmapped ? C3D_TexInitMipmap(&out->tex, h.width, h.height, format)
                       : C3D_TexInit(&out->tex, h.width, h.height, format);
        if (ok) {
            u32 bytes;
            u8 *pixels = C3D_Tex2DGetImagePtr(&out->tex, -1, &bytes);
            ok = pixels && bytes == h.length && fread(pixels, 1, bytes, f) == bytes && fgetc(f) == EOF;
            if (ok) {
                C3D_TexSetFilter(&out->tex, GPU_LINEAR, GPU_LINEAR);
                if (mipmapped) C3D_TexSetFilterMipmap(&out->tex, GPU_NEAREST);
                const GPU_TEXTURE_WRAP_PARAM wrap = repeat ? GPU_REPEAT : GPU_CLAMP_TO_EDGE;
                C3D_TexSetWrap(&out->tex, wrap, wrap);
                C3D_TexFlush(&out->tex);
            } else {
                C3D_TexDelete(&out->tex);
            }
        }
    }
    fclose(f);
    out->ready = ok;
    return ok;
}

void effectsTextureFree(EffectTexture *texture)
{
    if (texture->ready) C3D_TexDelete(&texture->tex);
    texture->ready = false;
    texture->trace = FX_OTHER;
}

bool effectsDrawInit(unsigned wanted)
{
    for (unsigned n = wanted > 1 ? 2 : 1; !buffer && n; n--) {
        buffer = linearAlloc((size_t)n * EFFECT_VIEW_VERTICES * sizeof *buffer);
        views = buffer ? n : 0;
    }
    used = 0;
    limit = EFFECT_VIEW_VERTICES;
    viewStart = peakFirst = peakSecond = refused = 0;
    second = false;
    open = false;
    return buffer != NULL;
}

void effectsDrawExit(void)
{
    if (buffer) linearFree(buffer);
    buffer = NULL;
    views = 0;
}

unsigned effectsDrawViews(void) { return views; }

const unsigned *effectsRoadTriangles(void)
{
    static unsigned triangles[FX_ROAD_COUNT];
    for (unsigned i = 1; i < FX_ROAD_COUNT; ++i) triangles[i] = roadCorners[i] / 3;
    return triangles;
}

void effectsDrawFrame(void)
{
    memset(roadCorners, 0, sizeof roadCorners);
    used = viewStart = 0;
    second = false;
    limit = EFFECT_VIEW_VERTICES;
}

const EffectVertex *effectsDrawRange(u32 *bytes)
{
    *bytes = buffer ? used * sizeof *buffer : 0;
    return buffer;
}

void effectsDrawPeaks(unsigned *mirror, unsigned *main, unsigned *lists)
{
    *mirror = peakFirst;
    *main = peakSecond;
    *lists = refused;
}

void effectsDrawNextView(void)
{
    const unsigned end = views * EFFECT_VIEW_VERTICES;
    limit = used + EFFECT_VIEW_VERTICES < end ? used + EFFECT_VIEW_VERTICES : end;
    viewStart = used;
    second = true;
}

void effectsDrawBegin(const C3D_Mtx *view, int modelViewLoc, int uvScaleLoc)
{
    uvLoc = uvScaleLoc;
    fogWasOn = false;
    open = buffer != NULL;
    if (!open) return;
    runCount = 0;
    /* Decals can follow fogged city geometry or a tinted vehicle. Establish the
     * unlit state here, including the first batch, before tracking transitions. */
    C3D_FogGasMode(GPU_NO_FOG, GPU_PLAIN_DENSITY, false);
    C3D_TexEnvInit(C3D_GetTexEnv(1));
    renderSetModelView(modelViewLoc, view);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, uvLoc, 1.0f / EFFECT_UV_ONE, 1.0f / EFFECT_UV_ONE, 1.0f / EFFECT_UV_ONE,
                  1.0f / EFFECT_UV_ONE);
    C3D_CullFace(GPU_CULL_NONE);
}

void effectsDrawSetUvScale(float scale)
{
    if (!open) return;
    submitRun();
    C3D_FVUnifSet(GPU_VERTEX_SHADER, uvLoc, scale, scale, scale, scale);
}

static bool drawList(const EffectVertex *vertices, unsigned count, const uint16_t *indices, unsigned corners,
                     const EffectTexture *texture, EffectBlend blend, bool depthWrite, bool fog)
{
    if (!open || !vertices || !count || !corners || corners % 3 || blend >= EFFECT_BLEND_COUNT) return false;
    const bool mask = blend == EFFECT_BLEND_DARKEN;
    if ((texture && !texture->ready) || (mask && !texture)) return false;
    if (indices && (count > EFFECT_VIEW_VERTICES || corners > EFFECT_VIEW_VERTICES)) return false;
    /* Store the indices after their vertices. Both are retired and flushed
     * together. The strip and index data never cost more than the flat list. */
    enum { PER_SLOT = sizeof(EffectVertex) / sizeof(uint16_t) };
    const unsigned packed = indices ? count + (corners + PER_SLOT - 1) / PER_SLOT : 0;
    const bool indexed = indices && packed < corners;
    const unsigned slots = indexed ? packed : corners;
    if (slots > limit - used) {
        refused++;
        return false;
    }
    EffectVertex *at = buffer + used;
    if (indices) {
        for (unsigned i = 0; i < corners; ++i) if (indices[i] >= count) return false;
    }
    if (indexed) {
        memcpy(at, vertices, count * sizeof *at);
        memcpy(at + count, indices, corners * sizeof *indices);
    } else if (indices) {
        for (unsigned i = 0; i < corners; ++i) at[i] = vertices[indices[i]];
    } else {
        memcpy(at, vertices, count * sizeof *at);
    }
    used += slots;
    if (second && texture && texture->trace && texture->trace < FX_ROAD_COUNT)
        roadCorners[texture->trace] += corners;
    /* effects_world.c draws the mirror first and calls effectsDrawNextView before the main view. */
    unsigned *peak = second ? &peakSecond : &peakFirst;
    if (used - viewStart > *peak) *peak = used - viewStart;

    if (!indexed && runCount && texture == runTexture && blend == runBlend && depthWrite == runDepthWrite && fog == fogWasOn) {
        runCount += corners;
        return true;
    }
    submitRun();
    C3D_BufInfo info;
    BufInfo_Init(&info);
    if (BufInfo_Add(&info, at, sizeof *at, 3, 0x210) < 0) return false;
    C3D_SetBufInfo(&info);

    C3D_TexEnv *env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    if (mask) {
        /* Both road masks are grey RGB565. Its 6-bit green channel carries
         * coverage, including the vertex fade. The source colour is black
         * even at full coverage. Empty texels neither draw nor occlude. */
        C3D_TexBind(0, (C3D_Tex *)&texture->tex);
        C3D_TexEnvSrc(env, C3D_RGB, GPU_CONSTANT, 0, 0);
        C3D_TexEnvColor(env, 0);
        C3D_TexEnvSrc(env, C3D_Alpha, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
        C3D_TexEnvOpAlpha(env, GPU_TEVOP_A_SRC_G, GPU_TEVOP_A_SRC_G, GPU_TEVOP_A_SRC_ALPHA);
        C3D_TexEnvFunc(env, C3D_Alpha, GPU_MODULATE);
    } else if (texture) {
        C3D_TexBind(0, (C3D_Tex *)&texture->tex);
        C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
        C3D_TexEnvFunc(env, C3D_Both, GPU_MODULATE);
    } else {
        C3D_TexEnvSrc(env, C3D_Both, GPU_PRIMARY_COLOR, 0, 0);
        C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
    }

    static const struct { GPU_BLENDFACTOR src, dst; } factors[EFFECT_BLEND_COUNT] = {
        {GPU_ONE, GPU_ZERO},
        {GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA},
        {GPU_SRC_ALPHA, GPU_ONE},
        {GPU_ZERO, GPU_ONE_MINUS_SRC_ALPHA},
    };
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, factors[blend].src, factors[blend].dst, GPU_ZERO, GPU_ONE);
    C3D_AlphaTest(mask || blend == EFFECT_BLEND_OPAQUE, GPU_GREATER, mask ? 0 : 127);
    C3D_DepthTest(true, GPU_GEQUAL, depthWrite ? GPU_WRITE_ALL : GPU_WRITE_COLOR);
    if (fog != fogWasOn) {
        C3D_FogGasMode(fog ? GPU_FOG : GPU_NO_FOG, GPU_PLAIN_DENSITY, false);
        fogWasOn = fog;
    }
    runTexture = texture;
    runBlend = blend;
    runDepthWrite = depthWrite;
    if (indexed) C3D_DrawElements(GPU_TRIANGLES, (int)corners, C3D_UNSIGNED_SHORT, at + count);
    else runCount = corners;
    return true;
}

bool effectsDrawTriangles(const EffectVertex *vertices, unsigned count, const EffectTexture *texture,
                          EffectBlend blend, bool depthWrite, bool fog)
{
    return drawList(vertices, count, NULL, count, texture, blend, depthWrite, fog);
}

bool effectsDrawIndexedMask(const EffectVertex *vertices, unsigned count, const uint16_t *indices,
                            unsigned corners, const EffectTexture *texture)
{
    return indices && drawList(vertices, count, indices, corners, texture, EFFECT_BLEND_DARKEN, false, false);
}

void effectsDrawEnd(void)
{
    if (!open) return;
    submitRun();
    open = false;
    if (fogWasOn) C3D_FogGasMode(GPU_NO_FOG, GPU_PLAIN_DENSITY, false);
    C3D_AlphaTest(false, GPU_ALWAYS, 0);
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, uvLoc, 1.0f / 64, 1.0f / 64, 1.0f / 64, 1.0f / 64);
}
