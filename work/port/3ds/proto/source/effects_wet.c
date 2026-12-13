/* See effects_wet.h. */
#include "effects_wet.h"

#include <math.h>
#include <string.h>

static int channel(int value, int target)
{
    const int out = (int)((float)value + 0.8f * (float)(target - value));
    return out < 0 ? 0 : out > 255 ? 255 : out;
}

uint32_t wetRoadColour(uint32_t argb)
{
    const int r = (int)((argb >> 16) & 255u), g = (int)((argb >> 8) & 255u), b = (int)(argb & 255u);
    const int grey = (r + g + b) / 3;
    const int t = (int)((float)grey + 0.7f * (0.4f - (float)grey));
    return 0xff000000u | (uint32_t)channel(r, t) << 16 | (uint32_t)channel(g, t) << 8 | (uint32_t)channel(b, t);
}

float wetRoadNormalY(const float p0[3], const float p1[3], const float p2[3])
{
    const float a[3] = {p2[0] - p1[0], p2[1] - p1[1], p2[2] - p1[2]};
    const float b[3] = {p0[0] - p1[0], p0[1] - p1[1], p0[2] - p1[2]};
    const float n[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    const float length = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    return length > 0.0f ? n[1] / length : 0.0f;
}

size_t wetRoadApply(uint32_t *argb, size_t vertexCount, const uint32_t *indices, const float *normalY,
                    size_t triangles, uint8_t *done)
{
    memset(done, 0, (vertexCount + 7) / 8);
    size_t rewritten = 0;
    for (size_t t = 0; t < triangles; t++) {
        if (!(normalY[t] > 0.7f)) continue;
        for (unsigned k = 0; k < 3; k++) {
            const size_t v = indices ? indices[3 * t + k] : 3 * t + k;
            if (v >= vertexCount || (done[v / 8] & (1u << (v % 8)))) continue;
            done[v / 8] |= (uint8_t)(1u << (v % 8));
            argb[v] = wetRoadColour(argb[v]);
            rewritten++;
        }
    }
    return rewritten;
}

size_t wetRoadCorners(const float *position, uint8_t *rgba, size_t corners)
{
    size_t rewritten = 0;
    for (size_t first = 0; first + 3 <= corners; first += 3) {
        const float *p = position + 3 * first;
        if (!(wetRoadNormalY(p, p + 3, p + 6) > 0.7f)) continue;
        for (unsigned k = 0; k < 3; k++) {
            uint8_t *c = rgba + 4 * (first + k);
            const uint32_t wet = wetRoadColour((uint32_t)c[3] << 24 | (uint32_t)c[0] << 16 | (uint32_t)c[1] << 8 | c[2]);
            c[0] = (uint8_t)(wet >> 16);
            c[1] = (uint8_t)(wet >> 8);
            c[2] = (uint8_t)wet;
            c[3] = (uint8_t)(wet >> 24);
            rewritten++;
        }
    }
    return rewritten;
}
