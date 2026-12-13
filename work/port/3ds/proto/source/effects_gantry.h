/* Start-line overhead gantry beam (0x8c04423a, Scaffolding), chevron sign boards (0x8c044a24,
 * BarrierArrow / BarrierArrowN + SLBack, drawn twice at 0.2 and 0.6 of Gate 0), and vertical side posts
 * (named model StartLine, drawn twice at A and B with a half-turn at B, 0x8c04325c..0x8c043330).
 * Pure C geometry builder (no 3DS headers; host/ASan testable).
 * Evidence: qa/evidence/E13c-startline-gantry-beam.md, qa/evidence/G-startline-gantry.md. */
#ifndef MSR_EFFECTS_GANTRY_H
#define MSR_EFFECTS_GANTRY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "effects_vertex.h"

enum {
    GANTRY_ARROW_VERTS = 60,   /* 2 boards x (front 2 + bottom 2 + rim 6 = 10 tris) = 60 verts */
    GANTRY_BACK_VERTS = 12,    /* 2 boards x back 2 tris = 12 verts */
    GANTRY_POLE_VERTS = 48,    /* 2 poles x 4 sides x 2 tris = 48 verts */
    GANTRY_BOARD_UV_ONE = 256, /* covers max board rim U = 8 and rim V = 0.03 in int16_t */
    GANTRY_POLE_UV_ONE = 64,   /* covers max scaffolding V = 445 (SHINJUKU_18) in int16_t */
    GANTRY_POST_UV_ONE = 64,   /* MSHM v2 UV scale emitted by tools/area_startline.py */
    GANTRY_POST_MAX_VERTS = 1024 /* both posts combined (disc StartLine is 88 tris = 264 verts x 2 = 528) */
};

typedef struct {
    EffectVertex arrowVerts[GANTRY_ARROW_VERTS];
    EffectVertex backVerts[GANTRY_BACK_VERTS];
    EffectVertex poleVerts[GANTRY_POLE_VERTS];
    int boardUTiles;
    int poleVTiles;
    bool ready;
} EffectsGantry;

/* Build world-space gantry triangle lists from Gate 0 endpoints A and B (already ground-probed).
 * Returns false if A and B are degenerate or non-finite. */
bool effectsGantryBuild(EffectsGantry *out, const float a[3], const float b[3], bool night);

/* Transform an unindexed MSHM v2 StartLine post mesh (tools/area_startline.py) into both world-space posts
 * at A (facing +X along B-A) and B (turned 180 deg about Y, facing A) with 0x8c0441d4's day/night colour.
 * Returns total vertices written (2 * mesh vertexCount), or 0 if the mesh or endpoints are invalid. */
size_t effectsGantryBuildPosts(const void *msh, size_t mshSize, const float a[3], const float b[3], bool night,
                               EffectVertex *out, size_t capacity);

/* Parse Gate 0 endpoints (bytes 56..79) from an MSRE v1/v2 event packet buffer. */
bool effectsGantryParseGate(const uint8_t *data, size_t size, float a[3], float b[3]);

#endif
