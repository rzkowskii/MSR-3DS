/* See effects_sparks.h. Every float operation keeps the original's order (build with -ffp-contract=off). */
#include "effects_sparks.h"

#include <math.h>
#include <stdbool.h>

enum { CAR_DISPLACEMENT = 0x40, CAR_CONTACT = 0x344, CAR_CONTACT_POINT = 0x348, CAR_CONTACT_NORMAL = 0x354 };

void sparksReset(Sparks *sparks) { memset(sparks, 0, sizeof *sparks); }

static void step(SparkBurst *s)
{
    if (s->life <= 0) return;
    s->life--;
    s->age++;
    if (s->life <= 0) return;
    for (unsigned i = 0; i < 3; i++) s->dir[i] = s->dir[i] * 0.7f;
    const float gravity = -9.81f / (30.0f * 30.0f);
    for (int32_t k = 0; k < s->count && k < SPARK_STREAKS; k++) {
        float *cur = s->streak[k].current, *prev = s->streak[k].previous;
        float v[3];
        for (unsigned i = 0; i < 3; i++) v[i] = cur[i] - prev[i];
        v[1] = v[1] + 2.5f * gravity;
        if (s->floor > cur[1]) {
            v[1] = -v[1] * 0.5f;
            v[0] = v[0] * 0.7f;
            v[2] = v[2] * 0.7f;
        }
        for (unsigned i = 0; i < 3; i++) {
            prev[i] = cur[i];
            cur[i] = cur[i] + v[i];
        }
    }
}

static float dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

static void spawn(Sparks *sparks, const uint8_t *record, float cameraX, uint32_t *rand)
{
    uint16_t flags;
    memcpy(&flags, record + CAR_CONTACT, sizeof flags);
    if (flags != 1) return; /* wall or static contact only, not another car */
    float v[3], n[3], p[3], t[3];
    for (unsigned i = 0; i < 3; i++) {
        v[i] = effectsRecordFloat(record, CAR_DISPLACEMENT + 4 * i);
        n[i] = effectsRecordFloat(record, CAR_CONTACT_NORMAL + 4 * i);
        p[i] = effectsRecordFloat(record, CAR_CONTACT_POINT + 4 * i);
    }
    const float speed = sqrtf(v[0] * v[0] + v[2] * v[2]);
    const float mph = speed / (1609.3f / (30.0f * 3600.0f));
    for (unsigned i = 0; i < 3; i++) t[i] = v[i] - n[i] * dot(v, n);
    const float dx = p[0] - cameraX, d2 = dx * dx;
    if (!(20.0f * 20.0f > d2 + d2 + d2)) return; /* x only (0x8c01d9ca) */
    const float across = t[0] == 0.0f && t[2] == 0.0f ? 0.0f : t[2] * t[2] + t[0] * t[0];
    if (!(across > 0.000625f)) return;
    const float floor = p[1];
    p[1] = p[1] + 0.4f;
    SparkBurst *s = NULL;
    for (unsigned i = 0; i < SPARK_BURSTS && !s; i++)
        if (sparks->burst[i].life < 1) s = &sparks->burst[i];
    if (!s) return;
    const int32_t count = mph < 8.0f ? (int32_t)mph : 8;
    const float length = sqrtf(dot(t, t));
    const float inverse = 1.0f / length, half = length * 0.5f;
    float unit[3];
    for (unsigned i = 0; i < 3; i++) unit[i] = t[i] * inverse;
    memcpy(s->pos, p, sizeof s->pos);
    memcpy(s->dir, t, sizeof s->dir);
    s->life = s->count = count;
    s->age = 0;
    s->floor = floor;
    s->colour0 = 0x80ff6000u;
    s->colour1 = 0x80800000u;
    for (int32_t k = 0; k < count; k++) {
        for (unsigned a = 0; a < 3; a++) {
            float j = unit[a] * (-1.0f + 0.0078125f * (float)(effectsRand(rand) & 0xff));
            j = j * half;
            s->streak[k].current[a] = p[a] + j;
            s->streak[k].previous[a] = p[a];
        }
    }
}

void sparksTick(Sparks *sparks, const uint8_t *const records[], unsigned count, float cameraX, uint32_t *rand)
{
    for (unsigned i = 0; i < SPARK_BURSTS; i++) step(&sparks->burst[i]);
    for (unsigned i = 0; i < count; i++)
        if (records[i]) spawn(sparks, records[i], cameraX, rand);
}

uint32_t sparksColour(int life, uint32_t colour0, uint32_t colour1)
{
    const int t = 8 - life;
    uint32_t out = 0;
    for (int shift = 24; shift >= 0; shift -= 8) {
        const int a = (int)((colour0 >> shift) & 255u), b = (int)((colour1 >> shift) & 255u);
        const int channel = a + (b - a) * t / 8;
        out |= ((uint32_t)(channel * t) >> 3) << shift;
    }
    return out;
}

size_t sparksTriangles(const Sparks *sparks, const EffectCamera *camera, EffectVertex *out, size_t capacity)
{
    size_t n = 0;
    for (unsigned i = 0; i < SPARK_BURSTS; i++) {
        const SparkBurst *s = &sparks->burst[i];
        if (s->life <= 0) continue;
        const uint32_t colour = sparksColour(s->life, s->colour0, s->colour1);
        if (!(colour & 0xffffffu)) continue;
        const uint8_t r = (uint8_t)(colour >> 16), g = (uint8_t)(colour >> 8), b = (uint8_t)colour;
        for (int32_t k = 0; k < s->count && k < SPARK_STREAKS && n + 6 <= capacity; k++) {
            const float *head = s->streak[k].current, *tail = s->streak[k].previous;
            float h[3], t[3];
            effectsCameraSpace(camera, head, h);
            effectsCameraSpace(camera, tail, t);
            if (!(h[2] > EFFECTS_NEAR_DEPTH && t[2] > EFFECTS_NEAR_DEPTH)) continue;
            /* Direction on the original's screen (y down), then 0.12 * focal / w pixels across it. */
            const float dx = t[0] / t[2] - h[0] / h[2];
            const float dy = -(t[1] / t[2] - h[1] / h[2]) * CAM_PIXEL_ASPECT;
            const float length = sqrtf(dx * dx + dy * dy);
            if (!(length > 0.0f)) continue;
            const float half = 0.12f / EFFECTS_W_PER_UNIT;
            const float ox = dy / length * half, oy = dx / length * half / CAM_PIXEL_ASPECT;
            const EffectVertex quad[4] = {
                effectsCameraVertex(camera, head, -ox, -oy, 1.2f, 0, 0, r, g, b),
                effectsCameraVertex(camera, tail, -ox, -oy, 1.2f, 0, 1, r, g, b),
                effectsCameraVertex(camera, head, ox, oy, 1.2f, 1, 0, r, g, b),
                effectsCameraVertex(camera, tail, ox, oy, 1.2f, 1, 1, r, g, b),
            };
            effectsQuad(quad, out + n);
            n += 6;
        }
    }
    return n;
}
