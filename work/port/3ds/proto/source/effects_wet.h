/* The wet road: at area load, for event Rain 1..5, the original rewrites the vertex colours of every
 * upward-facing city triangle (0x8c04cf28). Apply once, to the colours as loaded. Pure C, checked against
 * tools/effects_particles_oracle.py. qa/evidence/E14-smoke-sparks-weather.md section 4. */
#ifndef MSR_EFFECTS_WET_H
#define MSR_EFFECTS_WET_H

#include <stddef.h>
#include <stdint.h>

/* The colour rule for one vertex, ARGB in and out (alpha becomes 255). */
uint32_t wetRoadColour(uint32_t argb);
/* Y of the unit normal (p2-p1) x (p0-p1). For a triangle at an odd position in a strip the original negates
 * it; a list that already swaps those two corners (tools/area_to_msh.py does) needs no negation. */
float wetRoadNormalY(const float p0[3], const float p1[3], const float p2[3]);
/* Rewrites each vertex of every triangle whose normalY is above 0.7, once. indices has 3 entries per
 * triangle (NULL: triangle t uses vertices 3t..3t+2); done has (vertexCount+7)/8 bytes and is cleared here.
 * Returns the number of vertices rewritten. */
size_t wetRoadApply(uint32_t *argb, size_t vertexCount, const uint32_t *indices, const float *normalY,
                    size_t triangles, uint8_t *done);
/* The same for a de-indexed triangle list with 3 floats of position and 4 bytes r,g,b,a per corner (the
 * city mesh). The original shares a colour between the triangles of a strip, so here a corner of a steep
 * triangle that shared a strip vertex with a flat one stays dry. Returns the corners rewritten. */
size_t wetRoadCorners(const float *position, uint8_t *rgba, size_t corners);

#endif
