/* See shadow_car.h. Float operations keep the original's order (build with -ffp-contract=off). */
#include "shadow_car.h"

#include <math.h>
#include <stdbool.h>

enum { POLY_MAX = 12 }; /* a triangle cut by four lines has at most 7 corners */

static void normalise(float v[3])
{
    const float inverse = 1.0f / sqrtf(0.0f + v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    for (unsigned c = 0; c < 3; c++) v[c] = v[c] * inverse;
}

void shadowCarFootprint(const float body[16], float halfX, float halfZ, float corner[4][3])
{
    /* Light vector 0x8c1147b4: (1,1,1) normalised, set by CARS init 0x8c03b3fc; no race-time writer found
     * and the same by day and night. */
    float light[3] = {1.0f, 1.0f, 1.0f};
    normalise(light);
    const float shiftX = 0.15f / light[1] * light[0], shiftZ = 0.15f / light[1] * light[2];
    const float dx = 0.0f + light[0] * body[0] + light[1] * body[1] + light[2] * body[2];
    const float dz = 0.0f + light[0] * body[8] + light[1] * body[9] + light[2] * body[10];
    const unsigned flagX = 0.0f > dx ? 1u : 0u, flagZ = 0.0f > dz ? 2u : 0u;
    for (unsigned i = 0; i < 4; i++) {
        const float x = ((i & 1u) ? halfX : -halfX) * 1.2f;
        const float z = (i & 2u) ? halfZ : -halfZ;
        float *p = corner[i];
        for (unsigned c = 0; c < 3; c++) p[c] = body[c] * x + 0.0f * body[4 + c] + z * body[8 + c];
        p[1] = p[1] + body[13];
        p[0] = p[0] + ((i & 1u) == flagX ? body[12] - shiftX * fabsf(dx) : body[12]);
        p[2] = p[2] + ((i & 2u) == flagZ ? body[14] - shiftZ * fabsf(dz) : body[14]);
    }
}

/* 0x8c097690: out = row3 + p[0]*row0 + p[1]*row1 + p[2]*row2 in per-row FMAC order. */
static void transformPoint(const float body[16], const float p[3], float out[3])
{
    for (unsigned c = 0; c < 3; c++) out[c] = body[12 + c];
    for (unsigned r = 0; r < 3; r++)
        for (unsigned c = 0; c < 3; c++)
            out[c] = out[c] + p[r] * body[4 * r + c];
}

void shadowCarBeamFootprint(const float body[16], const float lamp[3], bool viewed, float corner[4][3])
{
    /* 0x8c0d0d70..0x8c0d1026: 10.0 x 5.5 for the viewed car, 5.0 x 3.5 for other cars. */
    const float length = viewed ? 10.0f : 5.0f;
    const float width = viewed ? 5.5f : 3.5f;
    const float farLen = length + -1.0f;
    const float rightIn[3] = {lamp[0], lamp[1], lamp[2]};
    const float leftIn[3] = {-lamp[0], lamp[1], lamp[2]};
    float pR[3], pL[3];
    transformPoint(body, rightIn, pR);
    transformPoint(body, leftIn, pL);
    for (unsigned c = 0; c < 3; c++) {
        const float r0 = body[c], r2 = body[8 + c];
        corner[3][c] = pR[c] - (r0 * width + farLen * r2);
        corner[1][c] = pR[c] - (-(r2 * 1.0f) + width * r0);
        corner[2][c] = pL[c] - (r2 * farLen - r0 * width);
        corner[0][c] = pL[c] - (-(r2 * 1.0f) - r0 * width);
    }
}

static float axisValue(const ShadowCorner *p, unsigned axis) { return axis ? p->v : p->u; }

/* One side of 0x8c0eae18: axis 0 = u, 1 = v; bound 0 or 1. */
static unsigned clipSide(const ShadowCorner *in, unsigned n, ShadowCorner *out, unsigned axis, float bound)
{
    unsigned count = 0;
    for (unsigned i = 0; i < n && count + 2 <= POLY_MAX; i++) {
        const ShadowCorner *a = &in[i], *b = &in[(i + 1) % n];
        const float av = axisValue(a, axis), bv = axisValue(b, axis);
        const bool aOut = bound == 0.0f ? bound > av : av > bound;
        const bool bOut = bound == 0.0f ? bound > bv : bv > bound;
        if (!aOut) out[count++] = *a;
        if (aOut != bOut) {
            const float t = (-av + bound) / (bv - av);
            ShadowCorner q = {a->x + t * (b->x - a->x), a->y + t * (b->y - a->y), a->z + t * (b->z - a->z),
                              a->u + t * (b->u - a->u), a->v + t * (b->v - a->v)};
            if (axis) q.v = bound;
            else q.u = bound;
            out[count++] = q;
        }
    }
    return count;
}

typedef struct {
    float minX, maxX, minZ, maxZ; /* footprint bounds, grid local */
    float x0, z0;                 /* corner 0, grid local */
    float e1x, e1z, e2x, e2z;     /* u and v edges */
    float inverse;
    float yLift;                  /* 0.02 shadow, 0.03 headlight beam */
    uint64_t seen[SHADOW_CAR_RECEIVERS];
    unsigned seenCount;
} Projection;

static size_t receiver(Projection *pr, const VehicleGroundGrid *ground, const CollisionTriangle *triangle,
                       ShadowCorner *out, size_t used, size_t capacity)
{
    const CollisionGrid *grid = ground->grid;
    const uint16_t index[3] = {triangle->index[0] & 0x7fffu, triangle->index[1] & 0x7fffu,
                               triangle->index[2] & 0x7fffu};
    const CollisionVertex v[3] = {grid->vertices[index[0]], grid->vertices[index[1]], grid->vertices[index[2]]};
    /* The original tests first z > max and last z < min on z-sorted triangles; "all three" is the same
     * there and does not depend on the pack keeping that order. */
    if ((v[0].z > pr->maxZ && v[1].z > pr->maxZ && v[2].z > pr->maxZ) ||
        (pr->minZ > v[0].z && pr->minZ > v[1].z && pr->minZ > v[2].z) ||
        (pr->minX > v[0].x && pr->minX > v[1].x && pr->minX > v[2].x) ||
        (v[0].x > pr->maxX && v[1].x > pr->maxX && v[2].x > pr->maxX))
        return used;
    const uint64_t key = (uint64_t)index[0] << 30 | (uint64_t)index[1] << 15 | index[2];
    for (unsigned i = 0; i < pr->seenCount; i++)
        if (pr->seen[i] == key) return used;

    ShadowCorner poly[2][POLY_MAX];
    unsigned code[3];
    for (unsigned j = 0; j < 3; j++) {
        const float dx = v[j].x - pr->x0, dz = v[j].z - pr->z0;
        const float u = (pr->e2z * dx - pr->e2x * dz) * pr->inverse;
        const float w = pr->e2z != 0.0f ? (dz - u * pr->e1z) / pr->e2z : (dx - u * pr->e1x) * (1.0f / pr->e2x);
        code[j] = (0.0f > u ? 1u : u > 1.0f ? 2u : 0u) | (0.0f > w ? 4u : w > 1.0f ? 8u : 0u);
        poly[0][j] = (ShadowCorner){v[j].x + ground->originX, v[j].y + pr->yLift, v[j].z + ground->originZ, u, w};
    }
    if (code[0] & code[1] & code[2]) return used;

    /* Uniform winding, from the grid-local edges. */
    float a[3] = {v[1].x - v[0].x, v[1].y - v[0].y, v[1].z - v[0].z};
    float b[3] = {v[2].x - v[1].x, v[2].y - v[1].y, v[2].z - v[1].z};
    normalise(a);
    normalise(b);
    if (!(a[2] * b[0] - b[2] * a[0] > 0.0f)) {
        const ShadowCorner swap = poly[0][1];
        poly[0][1] = poly[0][2];
        poly[0][2] = swap;
    }

    const unsigned mask = code[0] | code[1] | code[2];
    unsigned n = 3, from = 0;
    for (unsigned edge = 0; edge < 4; edge++) {
        if (!(mask & (1u << edge)) || !n) continue;
        n = clipSide(poly[from], n, poly[1 - from], edge >> 1, (float)(edge & 1u));
        from = 1 - from;
    }
    /* The original also draws one degenerate closing triangle per polygon; left out. */
    for (unsigned j = 1; j + 1 < n && used + 3 <= capacity; j++) {
        out[used++] = poly[from][0];
        out[used++] = poly[from][j];
        out[used++] = poly[from][j + 1];
    }
    if (pr->seenCount < SHADOW_CAR_RECEIVERS) pr->seen[pr->seenCount++] = key;
    return used;
}

static size_t projectQuad(const VehicleGroundGrid *ground, const float c[4][3], float yLift,
                          ShadowCorner *out, size_t capacity)
{
    float minX = c[0][0], maxX = c[0][0], minZ = c[0][2], maxZ = c[0][2];
    for (unsigned i = 1; i < 4; i++) {
        minX = fminf(minX, c[i][0]);
        maxX = fmaxf(maxX, c[i][0]);
        minZ = fminf(minZ, c[i][2]);
        maxZ = fmaxf(maxZ, c[i][2]);
    }
    Projection pr;
    pr.minX = minX - ground->originX;
    pr.maxX = maxX - ground->originX;
    pr.minZ = minZ - ground->originZ;
    pr.maxZ = maxZ - ground->originZ;
    pr.x0 = c[0][0] - ground->originX;
    pr.z0 = c[0][2] - ground->originZ;
    pr.e1x = c[1][0] - c[0][0];
    pr.e1z = c[1][2] - c[0][2];
    pr.e2x = c[2][0] - c[0][0];
    pr.e2z = c[2][2] - c[0][2];
    pr.inverse = 1.0f / (pr.e1x * pr.e2z - pr.e1z * pr.e2x);
    pr.yLift = yLift;
    pr.seenCount = 0;
    const float cell[4] = {pr.minX * ground->invCell, pr.maxX * ground->invCell,
                           pr.minZ * ground->invCell, pr.maxZ * ground->invCell};
    /* A broken pose (not finite, or far outside any area) casts nothing instead of walking the grid. */
    if (!isfinite(pr.inverse)) return 0;
    for (unsigned i = 0; i < 4; i++)
        if (!(fabsf(cell[i]) < 1000000.0f)) return 0;
    if ((int)cell[1] - (int)cell[0] > 4 || (int)cell[3] - (int)cell[2] > 4) return 0;

    size_t used = 0;
    for (int cz = (int)cell[2]; cz <= (int)cell[3]; cz++) {
        const int row = cz - ground->minCz;
        if (row < 0 || row >= ground->height) continue;
        for (int cx = (int)cell[0]; cx <= (int)cell[1]; cx++) {
            const int column = cx - ground->minCx;
            if (column < 0 || column >= ground->width) continue;
            const uint32_t entry = ground->table[(size_t)row * (size_t)ground->width + (size_t)column];
            if (!entry) continue;
            const CollisionCell *list = &ground->grid->cells[entry - 1];
            for (uint32_t i = 0; i < list->count; i++)
                used = receiver(&pr, ground, &list->triangles[i], out, used, capacity);
        }
    }
    return used;
}

size_t shadowCarProject(const VehicleGroundGrid *ground, const float body[16], float halfX, float halfZ,
                        ShadowCorner *out, size_t capacity)
{
    if (!ground || !ground->table || !ground->grid) return 0;
    float c[4][3];
    shadowCarFootprint(body, halfX, halfZ, c);
    return projectQuad(ground, c, 0.02f, out, capacity);
}

size_t shadowCarBeamProject(const VehicleGroundGrid *ground, const float body[16], const float lamp[3],
                            bool viewed, ShadowCorner *out, size_t capacity)
{
    if (!ground || !ground->table || !ground->grid || !lamp) return 0;
    float c[4][3];
    shadowCarBeamFootprint(body, lamp, viewed, c);
    return projectQuad(ground, c, 0.03f, out, capacity);
}

static int16_t fixed(float value)
{
    /* Clipped UVs are 0..1; the clamp only covers rounding of the interpolation. */
    return (int16_t)(fminf(fmaxf(value, 0.0f), 1.0f) * EFFECT_UV_ONE + 0.5f);
}

void shadowCarVertices(const ShadowCorner *in, size_t count, float fade, EffectVertex *out)
{
    const float level = fade * 192.0f;
    const uint8_t grey = level >= 255.0f ? 255 : level > 0.0f ? (uint8_t)level : 0;
    /* The pack stores texture row 0 at the GPU's v = 1. */
    for (size_t i = 0; i < count; i++)
        out[i] = (EffectVertex){in[i].x, in[i].y, in[i].z, fixed(in[i].u), fixed(1.0f - in[i].v),
                                grey, grey, grey, 255};
}

void shadowCarBeamVertices(const ShadowCorner *in, size_t count, EffectVertex *out)
{
    /* 0x8c0d1758: fixed vertex colour 0xff101010, no fade; texture row 0 at GPU v = 1. */
    for (size_t i = 0; i < count; i++)
        out[i] = (EffectVertex){in[i].x, in[i].y, in[i].z, fixed(in[i].u), fixed(1.0f - in[i].v),
                                16, 16, 16, 255};
}
