#include "effects_draw.h"
#include <stdio.h>
#include <string.h>

enum {
    /* One view's share, from the worst case (qa/evidence/V2-mirror-effects.md). Two frames are kept so the
     * GPU can read the last one. */
    EFFECT_VIEW_VERTICES = 16384,
    EFFECT_FRAMES = 2
};

static EffectVertex *buffer;
static unsigned frame, used, limit, views;
static unsigned viewStart, peakFirst, peakSecond, refused;
static bool second;
static bool open, fogWasOn;
static int uvLoc;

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
}

bool effectsDrawInit(unsigned wanted)
{
    for (unsigned n = wanted > 1 ? 2 : 1; !buffer && n; n--) {
        buffer = linearAlloc((size_t)EFFECT_FRAMES * n * EFFECT_VIEW_VERTICES * sizeof *buffer);
        views = buffer ? n : 0;
    }
    frame = used = 0;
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

void effectsDrawFrame(void)
{
    frame = (frame + 1) % EFFECT_FRAMES;
    used = viewStart = 0;
    second = false;
    limit = EFFECT_VIEW_VERTICES;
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
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, modelViewLoc, view);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, uvLoc, 1.0f / EFFECT_UV_ONE, 1.0f / EFFECT_UV_ONE, 1.0f / EFFECT_UV_ONE,
                  1.0f / EFFECT_UV_ONE);
    C3D_CullFace(GPU_CULL_NONE);
}

void effectsDrawSetUvScale(float scale)
{
    if (!open) return;
    C3D_FVUnifSet(GPU_VERTEX_SHADER, uvLoc, scale, scale, scale, scale);
}

bool effectsDrawTriangles(const EffectVertex *vertices, unsigned count, const EffectTexture *texture,
                          EffectBlend blend, bool depthWrite, bool fog)
{
    if (!open || !count || count % 3 || blend >= EFFECT_BLEND_COUNT) return false;
    if (count > limit - used) {
        refused++;
        return false;
    }
    EffectVertex *at = buffer + (size_t)frame * views * EFFECT_VIEW_VERTICES + used;
    memcpy(at, vertices, count * sizeof *at);
    GSPGPU_FlushDataCache(at, count * sizeof *at);
    used += count;
    /* effects_world.c draws the mirror first and calls effectsDrawNextView before the main view. */
    unsigned *peak = second ? &peakSecond : &peakFirst;
    if (used - viewStart > *peak) *peak = used - viewStart;

    C3D_BufInfo info;
    BufInfo_Init(&info);
    if (BufInfo_Add(&info, at, sizeof *at, 3, 0x210) < 0) return false;
    C3D_SetBufInfo(&info);

    C3D_TexEnv *env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    if (texture && texture->ready) {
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
        {GPU_ZERO, GPU_ONE_MINUS_SRC_COLOR},
    };
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, factors[blend].src, factors[blend].dst, GPU_ZERO, GPU_ONE);
    C3D_AlphaTest(blend == EFFECT_BLEND_OPAQUE, GPU_GREATER, 127);
    C3D_DepthTest(true, GPU_GEQUAL, depthWrite ? GPU_WRITE_ALL : GPU_WRITE_COLOR);
    if (fog != fogWasOn) {
        C3D_FogGasMode(fog ? GPU_FOG : GPU_NO_FOG, GPU_PLAIN_DENSITY, false);
        fogWasOn = fog;
    }
    C3D_DrawArrays(GPU_TRIANGLES, 0, (int)count);
    return true;
}

void effectsDrawEnd(void)
{
    if (!open) return;
    open = false;
    if (fogWasOn) C3D_FogGasMode(GPU_NO_FOG, GPU_PLAIN_DENSITY, false);
    C3D_AlphaTest(false, GPU_ALWAYS, 0);
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, uvLoc, 1.0f / 64, 1.0f / 64, 1.0f / 64, 1.0f / 64);
}
