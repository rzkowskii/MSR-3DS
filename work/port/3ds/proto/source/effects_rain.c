/* See effects_rain.h. Every float operation keeps the original's order (build with -ffp-contract=off). */
#include "effects_rain.h"

#include <math.h>

void rainReset(Rain *rain)
{
    memset(rain, 0, sizeof *rain);
    for (unsigned i = 0; i < RAIN_DROPS; i++) {
        rain->drop[i].floor = -10000.0f;
        rain->drop[i].state = 5;
        rain->drop[i].colour = RAIN_COLOUR;
    }
}

void rainFrame(Rain *rain, const EffectCamera *camera, unsigned ticks)
{
    const float f2 = camera->forward[0] * camera->forward[0] + camera->forward[1] * camera->forward[1] +
                     camera->forward[2] * camera->forward[2];
    const float r2 = camera->right[0] * camera->right[0] + camera->right[1] * camera->right[1] +
                     camera->right[2] * camera->right[2];
    /* Ignore uninitialised / degenerate view matrices (e.g. frame 0 before the first camera tick). */
    if (!(f2 > 0.5f && f2 < 2.0f && r2 > 0.5f && r2 < 2.0f && isfinite(camera->eye[0]) &&
          isfinite(camera->eye[1]) && isfinite(camera->eye[2])))
        return;
    if (rain->seen && !ticks) return;
    /* The first frame has no previous camera: take no motion from it. */
    for (unsigned i = 0; i < 3; i++)
        rain->previousEye[i] = rain->seen ? camera->eye[i] - (camera->eye[i] - rain->eye[i]) / (float)ticks
                                          : camera->eye[i];
    memcpy(rain->eye, camera->eye, sizeof rain->eye);
    memcpy(rain->forward, camera->forward, sizeof rain->forward);
    memcpy(rain->right, camera->right, sizeof rain->right);
    rain->seen = true;
}

static float spread(uint32_t *rand) { return (float)(effectsRand(rand) % 1000 - 500) * 0.04f; }

void rainTick(Rain *rain, int level, uint32_t *rand)
{
    if (level < 2 || !rain->seen) return;
    const float *eye = rain->eye;
    float centre[3];
    for (unsigned i = 0; i < 3; i++) centre[i] = eye[i] + 5.0f * (eye[i] - rain->previousEye[i]);
    centre[0] = centre[0] + 5.0f * rain->forward[0];
    centre[2] = centre[2] + 5.0f * rain->forward[2];
    const float k = (float)(level - 1) * 0.25f;
    for (unsigned n = 0; n < RAIN_DROPS; n++) {
        RainDrop *d = &rain->drop[n];
        if (d->state == 4 || d->state == 5) {
            const float dx = spread(rand);
            const float dz = spread(rand);
            const float dy = d->state == 5 ? spread(rand) : (float)(effectsRand(rand) % 1000) / 500.0f + 5.0f;
            d->state = 0;
            d->head[0] = centre[0] + dx;
            d->head[1] = centre[1] + dy;
            d->head[2] = centre[2] + dz;
            d->floor = eye[1] + -5.0f;
        }
        memcpy(d->tail, d->head, sizeof d->tail);
        d->head[1] = d->head[1] - 4.0f;
        if (!(d->head[1] > d->floor)) {
            d->head[1] = d->floor;
            d->state = 4;
            d->colour = RAIN_COLOUR;
        }
        if (d->state == 0) {
            d->head[0] = d->head[0] + 0.3f * 4.0f; /* fixed wind */
            for (unsigned i = 0; i < 3; i++) d->tail[i] = d->head[i] + k * (d->tail[i] - d->head[i]);
        }
    }
}

void rainLight(Rain *rain, int level, const RainLamp *lamp, unsigned times)
{
    if (level < 2 || !rain->seen) return; /* level 1 runs it too in the original, but draws no drop */
    /* Only a lamp within 20 units of a point 5 units to the camera's right (the original takes the matrix's
     * first row there, not the third as the drop placement does). */
    float c[3];
    for (unsigned i = 0; i < 3; i++) c[i] = (5.0f * rain->right[i] + rain->eye[i]) - lamp->position[i];
    if (!(400.0f > c[0] * c[0] + c[1] * c[1] + c[2] * c[2])) return;
    float reach = lamp->strength * 10.0f;
    reach = reach * reach;
    const bool aimed = lamp->direction[0] + lamp->direction[1] + lamp->direction[2] != 0.0f;
    for (unsigned n = 0; n < RAIN_DROPS; n++) { /* all 300, whatever the level draws */
        RainDrop *d = &rain->drop[n];
        float v[3];
        for (unsigned i = 0; i < 3; i++) v[i] = d->head[i] - lamp->position[i];
        const float squared = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
        if (!(reach > squared)) continue;
        float k = sqrtf(reach - squared) / sqrtf(reach);
        if (aimed) {
            const float unit = 1.0f / sqrtf(squared);
            const float facing = v[1] * unit * lamp->direction[1] + v[0] * unit * lamp->direction[0] +
                                 v[2] * unit * lamp->direction[2];
            if (!(facing > 0.0f)) continue; /* also a drop at the lamp itself: not a number */
            k = facing * k;
        }
        uint32_t out = 0;
        for (unsigned shift = 0; shift < 32; shift += 8) {
            uint32_t channel = ((d->colour >> shift) & 255u) + (uint32_t)((float)((lamp->colour >> shift) & 255u) * k) * times;
            out |= (channel > 0x40u ? 0x40u : channel) << shift;
        }
        d->colour = out;
    }
}

unsigned rainDrawn(int level)
{
    if (level < 2) return 0;
    const unsigned n = (unsigned)(level - 1) * RAIN_DROPS / 4u;
    return n < RAIN_DROPS ? n : RAIN_DROPS;
}

size_t rainTriangles(const Rain *rain, int level, const EffectCamera *camera, EffectVertex *out, size_t capacity)
{
    float motion[3];
    for (unsigned a = 0; a < 3; a++) motion[a] = rain->eye[a] - rain->previousEye[a];
    return rainTrianglesMoved(rain, level, camera, motion, out, capacity);
}

size_t rainTrianglesMoved(const Rain *rain, int level, const EffectCamera *camera, const float motion[3],
                          EffectVertex *out, size_t capacity)
{
    size_t n = 0;
    const unsigned drawn = rain->seen ? rainDrawn(level) : 0;
    for (unsigned i = 0; i < drawn && n + 6 <= capacity; i++) {
        const RainDrop *d = &rain->drop[i];
        if (d->state != 0) continue;
        float tail[3]; /* moved with the camera, so its motion does not stretch the streak */
        for (unsigned a = 0; a < 3; a++) tail[a] = d->tail[a] + motion[a];
        float h[3], t[3];
        effectsCameraSpace(camera, d->head, h);
        effectsCameraSpace(camera, tail, t);
        if (!(h[2] > EFFECTS_NEAR_DEPTH && t[2] > EFFECTS_NEAR_DEPTH)) continue;
        const float dx = t[0] / t[2] - h[0] / h[2];
        const float dy = -(t[1] / t[2] - h[1] / h[2]) * effectsPixelAspect(camera); /* the original's screen: y down */
        const float length = sqrtf(dx * dx + dy * dy);
        if (!(length > 0.0f)) continue;
        /* Widened sideways only, by 0.1 * focal / w pixels; head the drop's colour, tail black. */
        const uint8_t r = (uint8_t)(d->colour >> 16), g = (uint8_t)(d->colour >> 8), b = (uint8_t)d->colour;
        const float side = dy / length * (0.1f / EFFECTS_W_PER_UNIT);
        const EffectVertex quad[4] = {
            effectsCameraVertex(camera, d->head, -side, 0.0f, 1.0f, 0, 0, r, g, b),
            effectsCameraVertex(camera, tail, -side, 0.0f, 1.0f, 0, 1, 0, 0, 0),
            effectsCameraVertex(camera, d->head, side, 0.0f, 1.0f, 1, 0, r, g, b),
            effectsCameraVertex(camera, tail, side, 0.0f, 1.0f, 1, 1, 0, 0, 0),
        };
        effectsQuad(quad, out + n);
        n += 6;
    }
    return n;
}
