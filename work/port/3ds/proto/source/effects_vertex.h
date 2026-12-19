/* Vertex and blend types shared by the effect modules and effects_draw.c. No platform headers, so the
 * geometry builders compile in plain host tests. The layout matches the race vertex shader's attributes
 * (float3 position, short2 texcoord, ubyte4 colour), interleaved. */
#ifndef MSR_EFFECTS_VERTEX_H
#define MSR_EFFECTS_VERTEX_H

#include <stdint.h>

#define EFFECT_UV_ONE 4096 /* texcoord 1.0; range -8..+7.999 */

typedef struct {
    float x, y, z;
    int16_t u, v;
    uint8_t r, g, b, a; /* 255 is 1.0 */
} EffectVertex;

typedef enum {
    EFFECT_BLEND_OPAQUE,   /* source */
    EFFECT_BLEND_ALPHA,    /* src*a + dst*(1-a) */
    EFFECT_BLEND_ADD,      /* src*a + dst */
    EFFECT_BLEND_DARKEN,   /* dst*(1-coverage): grey shadow and tread masks, colour writes only */
    EFFECT_BLEND_COUNT
} EffectBlend;

_Static_assert(sizeof(EffectVertex) == 20, "effect vertices are 20 bytes");

#endif
