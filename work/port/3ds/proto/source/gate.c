#include "gate.h"
#include <stdint.h>
#include <string.h>

static float addProduct(float sum, float a, float b)
{
    /* Match separate single-precision operations in the retained p-code.
     * Prevent a host compiler from silently contracting this into an FMA. */
    volatile float product = a * b;
    return sum + product;
}

static float lineSide(float x, float z, float offset, const GatePoint *point)
{
    return addProduct(x * point->z, z, point->x) + offset;
}

float gateSignedSide(const GatePoint *a, const GatePoint *b, const GatePoint *point)
{
    float gx = a->x - b->x, gz = b->z - a->z;
    float gc = b->x * a->z - a->x * b->z;
    return lineSide(gx, gz, gc, point);
}

static int sameSide(float a, float b)
{
    uint32_t x, y;
    if (a == 0.0f || b == 0.0f) return 0;
    memcpy(&x, &a, sizeof x);
    memcpy(&y, &b, sizeof y);
    return ((x ^ y) & UINT32_C(0x80000000)) == 0;
}

GateHit gateIntersect(const GatePoint *a, const GatePoint *b,
                      const GatePoint *previous, const GatePoint *current,
                      GatePoint *intersection)
{
    float gx = a->x - b->x, gz = b->z - a->z;
    float gc = b->x * a->z - a->x * b->z;
    float p = lineSide(gx, gz, gc, previous);
    float q = lineSide(gx, gz, gc, current);
    if (sameSide(p, q)) return GATE_MISS;

    float mx = previous->x - current->x, mz = current->z - previous->z;
    float mc = current->x * previous->z - previous->x * current->z;
    p = addProduct(mx * a->z, mz, a->x) + mc;
    q = addProduct(mx * b->z, mz, b->x) + mc;
    if (sameSide(p, q)) return GATE_MISS;

    float denominator = gz * mx - mz * gx;
    if (denominator == 0.0f) return GATE_COLLINEAR;
    float reciprocal = 1.0f / denominator;
    intersection->x = (gx * mc - gc * mx) * reciprocal;
    intersection->z = (gc * mz - gz * mc) * reciprocal;
    return GATE_POINT;
}
