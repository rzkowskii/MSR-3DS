#include "scene_fog.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

static void storeCoefficient(uint8_t table[SCENE_FOG_ENTRIES], float x, float amount)
{
    const unsigned index = (unsigned)(x * SCENE_FOG_ENTRIES);
    table[SCENE_FOG_ENTRIES - 1 - index] = (uint8_t)(amount * 255.0f);
}

bool sceneFogTable(uint8_t output[SCENE_FOG_ENTRIES], const float values[2 * SCENE_FOG_KNOTS],
                   unsigned clearNear)
{
    if (clearNear > SCENE_FOG_ENTRIES) return false;
    bool ended = false;
    float previous = 0.0f;
    for (unsigned i = 0; i < SCENE_FOG_KNOTS; ++i) {
        const float x = values[2*i], y = values[2*i + 1];
        if (!isfinite(x) || !isfinite(y) || x < 0.0f || x > 1.0f || y < 0.0f || y > 1.0f ||
            (!ended && x < previous)) return false;
        ended |= x == 1.0f;
        previous = x;
    }

    const float step = 1.0f / SCENE_FOG_ENTRIES;
    float x = 0.0f;
    while (x < values[0]) {
        storeCoefficient(output, x, values[1]);
        x += step;
    }
    for (unsigned i = 0; i + 1 < SCENE_FOG_KNOTS; ++i) {
        const float left = values[2*i], right = values[2*i + 2];
        const float first = values[2*i + 1], next = values[2*i + 3];
        /* Each segment starts at its own left knot before stepping in 1/128s. */
        x = left;
        while (x < right) {
            const float amount = ((x - left) * (next - first)) / (right - left) + first;
            storeCoefficient(output, x, amount);
            x += step;
        }
        if (right == 1.0f || left == 1.0f) break;
    }
    while (x < 1.0f) {
        storeCoefficient(output, x, values[2 * SCENE_FOG_KNOTS - 1]);
        x += step;
    }
    memset(output + SCENE_FOG_ENTRIES - clearNear, 0, clearNear);
    return true;
}

static uint32_t readLe32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | (uint32_t)bytes[1] << 8 |
           (uint32_t)bytes[2] << 16 | (uint32_t)bytes[3] << 24;
}

bool sceneFogRead(SceneFog *out, const char *path)
{
    enum { HEADER_SIZE = 16 };
    uint8_t bytes[HEADER_SIZE + 2 * SCENE_FOG_KNOTS * 4];
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    bool ok = fread(bytes, 1, sizeof bytes, file) == sizeof bytes && fgetc(file) == EOF && !ferror(file);
    if (fclose(file) != 0 || !ok || memcmp(bytes, "MSRFOG1", 8)) return false;

    SceneFog fog;
    fog.rgb = readLe32(bytes + 8);
    fog.density = (uint16_t)(bytes[12] | bytes[13] << 8);
    fog.passes = bytes[15];
    if (fog.rgb > 0xffffff || !fog.passes || (fog.passes & ~(SCENE_FOG_CITY | SCENE_FOG_SKY)))
        return false;
    float values[2 * SCENE_FOG_KNOTS];
    _Static_assert(sizeof(float) == 4, "scene fog packets use binary32");
    for (unsigned i = 0; i < 2 * SCENE_FOG_KNOTS; ++i) {
        const uint32_t bits = readLe32(bytes + HEADER_SIZE + 4*i);
        memcpy(&values[i], &bits, sizeof bits);
    }
    if (!sceneFogTable(fog.coefficient, values, bytes[14])) return false;
    *out = fog;
    return true;
}

static float transmittance(const SceneFog *fog, float scale, float forwardDepth)
{
    const float argument = fmaxf(1.0f, fminf(255.9999f, scale / forwardDepth));
    int exponent;
    const float fraction = frexpf(argument, &exponent);
    const float mantissa = fraction * 32.0f - 16.0f;
    const unsigned bin = (unsigned)mantissa;
    const unsigned index = (unsigned)(exponent - 1) * 16 + bin;
    const float first = fog->coefficient[index];
    const float next = fog->coefficient[index < SCENE_FOG_ENTRIES - 1 ? index + 1 : index];
    const float amount = first + (next - first) * (mantissa - bin);
    return 1.0f - amount / 255.0f;
}

void sceneFogLut(const SceneFog *fog, float near, float far, float output[2 * SCENE_FOG_ENTRIES])
{
    const int exponent = (int)(fog->density & 0xff);
    /* The captured racing projection supplies reciprocal W of 0.1 / forward depth. */
    const float scale = ldexpf((fog->density >> 8) / 128.0f, exponent < 128 ? exponent : exponent - 256) * 0.1f;
    float next = transmittance(fog, scale, far);
    for (unsigned i = 0; i < SCENE_FOG_ENTRIES; ++i) {
        const float first = next;
        const float depth = (i + 1) / (float)SCENE_FOG_ENTRIES;
        next = transmittance(fog, scale, far * near / (depth * (far - near) + near));
        output[i] = first;
        output[SCENE_FOG_ENTRIES + i] = next - first;
    }
}
