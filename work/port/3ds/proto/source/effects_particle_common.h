/* What the particle effects share (smoke, sparks, rain): the original's random numbers, the camera the
 * billboards are built for, and car record reads. No platform headers.
 * Evidence: qa/evidence/E14-smoke-sparks-weather.md. */
#ifndef MSR_EFFECTS_PARTICLE_COMMON_H
#define MSR_EFFECTS_PARTICLE_COMMON_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "camera_race.h" /* CAM_PIXEL_ASPECT */
#include "effects_vertex.h"

/* The renders of SPRAY (0x8c050034), RAINDROPS (0x8c04c5c2) and SPARKS (0x8c04e11c) multiply the identity by
 * the view-projection at 0x8c1ac58c (0x8c09309c). Its w column has length 10.0 in retail race RAM, so their w
 * is ten times the depth in world units, and a size of k * focal / w pixels is k / 10 units. Particle positions
 * and speeds are in world units and are not affected. */
#define EFFECTS_W_PER_UNIT 10.0f
/* The same renders drop a point whose 1/w is 1.0 or more ([0x8c1ac42c]): 0.1 units in front of the eye. */
#define EFFECTS_NEAR_DEPTH (1.0f / EFFECTS_W_PER_UNIT)

/* 0x8c02fc08, state 0x8c114888. All effects draw from one state, so the call order is part of the result. */
static inline int effectsRand(uint32_t *state)
{
    *state = *state * 0x41c64e6du + 12345u;
    return (int)((*state >> 16) & 0x7fffu);
}

/* World to screen as the effect builders need it: unit axes of the camera that draws the frame. */
typedef struct {
    float eye[3], right[3], up[3], forward[3];
    float pixelAspect; /* the lens's vertical over horizontal scale; 0 = the main view's CAM_PIXEL_ASPECT */
} EffectCamera;

static inline float effectsPixelAspect(const EffectCamera *camera)
{
    return camera->pixelAspect > 0.0f ? camera->pixelAspect : CAM_PIXEL_ASPECT;
}

/* p in camera space: right, up, depth. */
static inline void effectsCameraSpace(const EffectCamera *camera, const float p[3], float out[3])
{
    const float d[3] = {p[0] - camera->eye[0], p[1] - camera->eye[1], p[2] - camera->eye[2]};
    out[0] = d[0] * camera->right[0] + d[1] * camera->right[1] + d[2] * camera->right[2];
    out[1] = d[0] * camera->up[0] + d[1] * camera->up[1] + d[2] * camera->up[2];
    out[2] = d[0] * camera->forward[0] + d[1] * camera->forward[1] + d[2] * camera->forward[2];
}

/* World vertex at p + dx*right + dy*up, moved toward the eye by 1/nearer (the screen position stays).
 * u, v are the original's texture coordinates (v = 0 is the first row of the texture). */
static inline EffectVertex effectsCameraVertex(const EffectCamera *camera, const float p[3], float dx, float dy,
                                               float nearer, int u, int v, uint8_t grey_r, uint8_t grey_g,
                                               uint8_t grey_b)
{
    float q[3];
    for (unsigned i = 0; i < 3; i++) {
        q[i] = p[i] + dx * camera->right[i] + dy * camera->up[i];
        if (nearer != 1.0f) q[i] = camera->eye[i] + (q[i] - camera->eye[i]) / nearer;
    }
    return (EffectVertex){q[0], q[1], q[2], (int16_t)(u * EFFECT_UV_ONE), (int16_t)((1 - v) * EFFECT_UV_ONE),
                          grey_r, grey_g, grey_b, 255};
}

/* A quad given in the original's strip order (0,1,2,3) as two triangles. */
static inline void effectsQuad(const EffectVertex q[4], EffectVertex *out)
{
    out[0] = q[0];
    out[1] = q[1];
    out[2] = q[2];
    out[3] = q[2];
    out[4] = q[1];
    out[5] = q[3];
}

static inline float effectsRecordFloat(const uint8_t *record, unsigned offset)
{
    float value;
    memcpy(&value, record + offset, sizeof value);
    return value;
}

#endif
