/* See effects_gantry.h and qa/evidence/E13c-startline-gantry-beam.md. */
#include "effects_gantry.h"

#include <math.h>
#include <string.h>

static int16_t clampUv(float scaled)
{
    if (scaled >= 32767.0f) return 32767;
    if (scaled <= -32767.0f) return -32767;
    return (int16_t)lroundf(scaled);
}

static EffectVertex makeVert(const float p[3], float u, float vDc, int uvOne, uint8_t grey)
{
    /* PICA200 texture V=1 is top of image (Dreamcast V=0); flip V so chevrons point down. */
    return (EffectVertex){
        p[0], p[1], p[2],
        clampUv(u * (float)uvOne),
        clampUv((1.0f - vDc) * (float)uvOne),
        grey, grey, grey, 255,
    };
}

/* Expand a triangle strip of n vertices (indices into pts[]) into 3*(n-2) triangle vertices. */
static size_t emitStrip(EffectVertex *out, const float (*pts)[3], const unsigned *idx,
                        const float *us, const float *vs, unsigned n, int uvOne, uint8_t grey)
{
    size_t w = 0;
    for (unsigned i = 0; i + 2 < n; i++) {
        const unsigned a = i, b = (i & 1u) ? i + 2 : i + 1, c = (i & 1u) ? i + 1 : i + 2;
        out[w++] = makeVert(pts[idx[a]], us[a], vs[a], uvOne, grey);
        out[w++] = makeVert(pts[idx[b]], us[b], vs[b], uvOne, grey);
        out[w++] = makeVert(pts[idx[c]], us[c], vs[c], uvOne, grey);
    }
    return w;
}

bool effectsGantryBuild(EffectsGantry *out, const float a[3], const float b[3], bool night)
{
    memset(out, 0, sizeof *out);
    for (int i = 0; i < 3; i++)
        if (!isfinite(a[i]) || !isfinite(b[i])) return false;

    const float dx = b[0] - a[0], dz = b[2] - a[2];
    const float lenSq = dx * dx + dz * dz;
    if (!(lenSq >= 0.01f)) return false;
    const float len = sqrtf(lenSq);
    const float ux = dx / len, uz = dz / len;
    const float px = -uz, pz = ux;
    const float y0 = a[1] >= b[1] ? a[1] : b[1];

    /* 1. Chevron sign boards (0x8c044a24 + 0x8c043082): two draws at +0.2*(B-A) and +0.6*(B-A). */
    const float segDx = 0.2f * dx, segDz = 0.2f * dz;
    const float segLen = sqrtf(segDx * segDx + segDz * segDz);
    const int uTiles = (int)(segLen / 1.5f + 1.0f);
    const float U = (float)uTiles;
    const float yTop = y0 + 4.6f + 0.75f;
    const float yBot = y0 + 4.6f - 0.75f;
    const float pf = 0.075f, pb = 0.025f, pad = 0.1f;
    const uint8_t frontGrey = night ? 0xffu : 0x90u;

    static const float fracs[2] = {0.2f, 0.6f};
    size_t aw = 0, bw = 0;
    for (unsigned bi = 0; bi < 2; bi++) {
        const float sx0 = a[0] + fracs[bi] * dx, sz0 = a[2] + fracs[bi] * dz;
        const float sx1 = sx0 + segDx, sz1 = sz0 + segDz;
        const float bv[8][3] = {
            {sx0 + pf * px - pad * ux, yTop, sz0 + pf * pz - pad * uz},
            {sx0 + pb * px - pad * ux, yTop, sz0 + pb * pz - pad * uz},
            {sx1 + pb * px + pad * ux, yTop, sz1 + pb * pz + pad * uz},
            {sx1 + pf * px + pad * ux, yTop, sz1 + pf * pz + pad * uz},
            {sx0 + pf * px - pad * ux, yBot, sz0 + pf * pz - pad * uz},
            {sx0 + pb * px - pad * ux, yBot, sz0 + pb * pz - pad * uz},
            {sx1 + pb * px + pad * ux, yBot, sz1 + pb * pz + pad * uz},
            {sx1 + pf * px + pad * ux, yBot, sz1 + pf * pz + pad * uz},
        };
        /* Strip 0 (front, BarrierArrow/N), Strip 1 (back, SLBack), Strip 2 (bottom), Strip 3 (rim). */
        const unsigned s0i[4] = {0, 4, 3, 7};
        const float s0u[4] = {0.0f, 0.0f, U, U}, s0v[4] = {0.0f, 1.0f, 0.0f, 1.0f};
        aw += emitStrip(out->arrowVerts + aw, bv, s0i, s0u, s0v, 4, GANTRY_BOARD_UV_ONE, frontGrey);

        const unsigned s1i[4] = {2, 6, 1, 5};
        bw += emitStrip(out->backVerts + bw, bv, s1i, s0u, s0v, 4, GANTRY_BOARD_UV_ONE, 0x20u);

        const unsigned s2i[4] = {4, 5, 7, 6};
        const float s2v[4] = {0.0f, 0.03f, 0.0f, 0.03f};
        aw += emitStrip(out->arrowVerts + aw, bv, s2i, s0u, s2v, 4, GANTRY_BOARD_UV_ONE, 0x10u);

        const unsigned s3i[8] = {5, 4, 1, 0, 2, 3, 6, 7};
        const float s3u[8] = {0.0f, 0.0f, 1.0f, 1.0f, U + 1.0f, U + 1.0f, U + 2.0f, U + 2.0f};
        const float s3v[8] = {0.0f, 0.03f, 0.0f, 0.03f, 0.0f, 0.03f, 0.0f, 0.03f};
        aw += emitStrip(out->arrowVerts + aw, bv, s3i, s3u, s3v, 8, GANTRY_BOARD_UV_ONE, 0xa0u);
    }

    /* 2. Horizontal scaffolding poles (0x8c04423a): two 0.10 m x 0.10 m square tubes at y0 + 5.0 and y0 + 4.5. */
    const float r = 0.05f;
    const int vTiles = (int)((len + 1.0f) / (2.0f * r));
    const float V = (float)vTiles;
    const uint8_t poleGrey = night ? 0x30u : 0x80u;
    const float ys[4] = {y0 + 4.95f, y0 + 5.05f, y0 + 4.45f, y0 + 4.55f};
    float pv[16][3];
    for (unsigned yi = 0; yi < 4; yi++) {
        pv[yi * 4 + 0][0] = a[0] + r * px - r * ux; pv[yi * 4 + 0][1] = ys[yi]; pv[yi * 4 + 0][2] = a[2] + r * pz - r * uz;
        pv[yi * 4 + 1][0] = a[0] - r * px - r * ux; pv[yi * 4 + 1][1] = ys[yi]; pv[yi * 4 + 1][2] = a[2] - r * pz - r * uz;
        pv[yi * 4 + 2][0] = b[0] - r * px + r * ux; pv[yi * 4 + 2][1] = ys[yi]; pv[yi * 4 + 2][2] = b[2] - r * pz + r * uz;
        pv[yi * 4 + 3][0] = b[0] + r * px + r * ux; pv[yi * 4 + 3][1] = ys[yi]; pv[yi * 4 + 3][2] = b[2] + r * pz + r * uz;
    }
    const unsigned pOrder[10] = {3, 0, 2, 1, 6, 5, 7, 4, 3, 0};
    const float pu[10] = {0.0f, 0.0f, 1.0f, 1.0f, 2.0f, 2.0f, 3.0f, 3.0f, 4.0f, 4.0f};
    const float pvUv[10] = {0.0f, V, 0.0f, V, 0.0f, V, 0.0f, V, 0.0f, V};
    size_t pw = 0;
    for (unsigned pi = 0; pi < 2; pi++) {
        unsigned idx[10];
        for (unsigned k = 0; k < 10; k++) idx[k] = pi * 8u + pOrder[k];
        pw += emitStrip(out->poleVerts + pw, pv, idx, pu, pvUv, 10, GANTRY_POLE_UV_ONE, poleGrey);
    }

    out->boardUTiles = uTiles;
    out->poleVTiles = vTiles;
    out->ready = (aw == GANTRY_ARROW_VERTS && bw == GANTRY_BACK_VERTS && pw == GANTRY_POLE_VERTS);
    return out->ready;
}

static uint16_t readU16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static int16_t readI16(const uint8_t *p)
{
    return (int16_t)readU16(p);
}

static uint32_t readU32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int32_t readI32(const uint8_t *p)
{
    return (int32_t)readU32(p);
}

static float readF32(const uint8_t *p)
{
    const uint32_t w = readU32(p);
    float f;
    memcpy(&f, &w, sizeof f);
    return f;
}

size_t effectsGantryBuildPosts(const void *msh, size_t mshSize, const float a[3], const float b[3], bool night,
                               EffectVertex *out, size_t capacity)
{
    enum { MSHM_HEADER = 32, MSHM_STRIDE = 20 };
    if (!msh || !a || !b || !out || mshSize < MSHM_HEADER) return 0;
    const uint8_t *bytes = msh;
    if (memcmp(bytes, "MSHM", 4) != 0) return 0;
    const uint16_t version = readU16(bytes + 4);
    const uint32_t vertexCount = readU32(bytes + 8);
    const uint32_t indexCount = readU32(bytes + 12);
    const uint32_t stride = readU32(bytes + 16);
    if (version != 2u || indexCount != 0u || stride != MSHM_STRIDE || vertexCount == 0u || (vertexCount % 3u) != 0u)
        return 0;
    if ((size_t)vertexCount > capacity / 2u || mshSize != MSHM_HEADER + (size_t)vertexCount * MSHM_STRIDE)
        return 0;
    for (int i = 0; i < 3; i++)
        if (!isfinite(a[i]) || !isfinite(b[i])) return 0;
    const float dx = b[0] - a[0], dz = b[2] - a[2];
    const float lenSq = dx * dx + dz * dz;
    if (!(lenSq >= 0.01f)) return 0;
    const float len = sqrtf(lenSq);
    const float ux = dx / len, uz = dz / len;
    const float y0 = a[1] >= b[1] ? a[1] : b[1];
    /* 0x8c0441d4 overwrites every StartLine strip colour to 0x80808080 (day) or 0x80303030 (night). */
    const uint8_t grey = night ? 0x30u : 0x80u;
    const float invPos = 1.0f / 262144.0f;
    const uint8_t *verts = bytes + MSHM_HEADER;
    /* 0x8c0432c0..0x8c043330: row-major 4x4 (p * M via 0x8c097690).
     * Post 0 at A: row0=(ux,0,uz), row2=(-uz,0,ux), row3=(Ax,y0,Az).
     * Post 1 at B: row0=(-ux,0,-uz), row2=(uz,0,-ux), row3=(Bx,y0,Bz). */
    for (unsigned post = 0; post < 2; post++) {
        const float sign = post == 0 ? 1.0f : -1.0f;
        const float ox = post == 0 ? a[0] : b[0];
        const float oz = post == 0 ? a[2] : b[2];
        const float rx = sign * ux, rz = sign * uz;
        EffectVertex *dst = out + (size_t)post * vertexCount;
        for (uint32_t i = 0; i < vertexCount; i++) {
            const uint8_t *v = verts + (size_t)i * MSHM_STRIDE;
            const float lx = (float)readI32(v + 0) * invPos;
            const float ly = (float)readI32(v + 4) * invPos;
            const float lz = (float)readI32(v + 8) * invPos;
            dst[i] = (EffectVertex){
                lx * rx - lz * rz + ox,
                ly + y0,
                lx * rz + lz * rx + oz,
                readI16(v + 16),
                readI16(v + 18),
                grey, grey, grey, 255,
            };
        }
    }
    return 2u * (size_t)vertexCount;
}

bool effectsGantryParseGate(const uint8_t *data, size_t size, float a[3], float b[3])
{
    if (!data || size < 80 || memcmp(data, "MSRE", 4) != 0) return false;
    const uint32_t version = readU32(data + 4);
    if (version != 1u && version != 2u) return false;
    for (int i = 0; i < 3; i++) {
        a[i] = readF32(data + 56 + 4 * i);
        b[i] = readF32(data + 68 + 4 * i);
        if (!isfinite(a[i]) || !isfinite(b[i]) || fabsf(a[i]) >= 8192.0f || fabsf(b[i]) >= 8192.0f) return false;
    }
    const float dx = b[0] - a[0], dz = b[2] - a[2];
    return dx * dx + dz * dz >= 0.01f;
}
