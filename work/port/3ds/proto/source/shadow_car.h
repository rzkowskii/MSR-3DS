/* The car shadow projector 0x8c0d0200, night headlight road-beam projector 0x8c0d0d70 ("BeamTest"), and their
 * shared clipper 0x8c0eae18: the road collision triangles under a car or ahead of its headlamps, cut to the
 * footprint rectangle, 0.02 (shadow) or 0.03 (beam) above the road. No height or normal test, as in the original.
 * qa/evidence/E14-shadows-skidmarks.md, qa/evidence/E14c-headlight-beam.md; checked bit for bit by
 * tools/check_shadow_skid.py. Pure C. */
#ifndef MSR_SHADOW_CAR_H
#define MSR_SHADOW_CAR_H

#include <stdbool.h>
#include <stddef.h>
#include "effects_vertex.h"
#include "vehicle_groundprobe.h"

enum {
    SHADOW_CAR_RECEIVERS = 400,   /* de-duplication list; past it drawing continues without it */
    SHADOW_CAR_CORNERS = 3 * 512  /* room for one car; the checker's two-layer meshes needed 70 triangles */
};

typedef struct { float x, y, z, u, v; } ShadowCorner;

/* body: the car record's 4x4 (row axes, position in row 3). halfX/halfZ: car definition +0x288/+0x290. */
void shadowCarFootprint(const float body[16], float halfX, float halfZ, float corner[4][3]);
/* Writes a world space triangle list with the original's UVs; returns the corner count (a multiple of 3).
 * Triangles that do not fit are left out. */
size_t shadowCarProject(const VehicleGroundGrid *ground, const float body[16], float halfX, float halfZ,
                        ShadowCorner *out, size_t capacity);
/* Vertex colour is trunc(fade * 192) grey (tint 0xffc0c0c0 in clear weather). */
void shadowCarVertices(const ShadowCorner *in, size_t count, float fade, EffectVertex *out);

/* Night headlight road-beam projector 0x8c0d0d70. lamp: car model +0xfc (car_lamps.bin EFFECTS_LAMP_HEAD).
 * viewed: true for the camera's viewed car (10.0 x 5.5), false for other cars (5.0 x 3.5). */
void shadowCarBeamFootprint(const float body[16], const float lamp[3], bool viewed, float corner[4][3]);
size_t shadowCarBeamProject(const VehicleGroundGrid *ground, const float body[16], const float lamp[3],
                            bool viewed, ShadowCorner *out, size_t capacity);
/* Vertex colour is fixed 0xff101010 (16, 16, 16, 255), no weather fade. */
void shadowCarBeamVertices(const ShadowCorner *in, size_t count, EffectVertex *out);

#endif
