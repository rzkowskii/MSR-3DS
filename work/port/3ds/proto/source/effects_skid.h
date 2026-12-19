/* Skid marks: the original TYRE_TRACKS task (init 0x8c03d808, update 0x8c03dcbc, render 0x8c03d8b4,
 * release one car 0x8c03e49c). qa/evidence/E14-shadows-skidmarks.md. Pure C, host tested bit for bit
 * against tools/shadow_skid_oracle.py (tools/check_shadow_skid.py). */
#ifndef MSR_EFFECTS_SKID_H
#define MSR_EFFECTS_SKID_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "effects_vertex.h"

enum {
    SKID_NODES = 384,  /* segments shared by all cars (0x8c5231e0) */
    SKID_STRIPS = 64,  /* strip headers (0x8c522fe0) */
    SKID_CARS = 8      /* per-car state slots; the port races at most 6 */
};

typedef struct {
    float p[3], d[3];   /* start point, end minus start */
    float w0[2], w1[2]; /* half width (x,z) at the start and at the end */
    int32_t i0, i1;     /* grey levels */
    int16_t next, strip; /* -1 = none */
} SkidNode;

typedef struct { int16_t head, count, used; } SkidStrip;

/* What the original keeps in the car record: wheel+0x60/+0x62, car+0x420, +0x450 and +0x45c. Kept here
 * so the effect never writes into the simulation's record. */
typedef struct {
    int16_t strip[4], last[4];
    float prev[4][3];
    float prevSide[3];
    float prevSlip[4];
} SkidCar;

typedef struct {
    SkidNode node[SKID_NODES];
    SkidStrip strips[SKID_STRIPS];
    uint16_t nodeCursor, stripCursor;
    SkidCar car[SKID_CARS];
} Skid;

/* One vertex of a strip as the original builds it: position relative to the head's start point. */
typedef struct {
    float pos[3];
    float u, v;
    uint32_t colour; /* 0x00LLLLLL */
} SkidStripVertex;

/* Race start and restart: all marks gone, previous points zero. */
void skidReset(Skid *skid);
/* A car was reset or moved: its strips stop growing, the marks stay (0x8c03e49c). */
void skidReleaseCar(Skid *skid, unsigned car);
/* Once per race tick after the vehicle step, never while paused. records[i] is car i's native 0x508-byte
 * record (NULL: car not in the race); cameraX is view 0's camera. Cars far in X with no live strip only
 * remember where they are. Also stands in for the SPRAY task's copy of wheel slip into car+0x45c (tyre
 * smoke setting on, the default). Returns true if the render geometry may have changed. */
bool skidTick(Skid *skid, const uint8_t *const records[], unsigned count, float cameraX);

/* The original's weather fade (cars and marks): 1 when fog is 0 (or unknown); fog is the race's Fog level
 * 1 or 2 ([0x8c1a3f38]). The 1/3 draw-distance branch ([0x8c53b73c], meaning unknown) is the divideBy3 flag. */
float skidFogFade(const float point[3], const float camera[3], int fog, int divideBy3);

/* Strip in slot `strip` as the original's vertex packet (0x8c03d8b4). Returns the vertex count
 * (0: slot empty), at most capacity; origin receives the head's start point. */
unsigned skidStripVertices(const Skid *skid, unsigned strip, const float camera[3], int fog, int divideBy3,
                           float origin[3], SkidStripVertex *out, unsigned capacity);
/* One pair at the start of each strip, then one new pair per segment.
 * Rebuild only after reset or a changed tick. Neither view owns this storage. */
enum { SKID_VERTICES = 2 * (SKID_NODES + SKID_STRIPS), SKID_CORNERS = 6 * SKID_NODES };
typedef struct {
    EffectVertex vertices[SKID_VERTICES];
    uint16_t indices[SKID_CORNERS];
    uint16_t first[SKID_STRIPS + 1];
    float fade[SKID_STRIPS];
    unsigned count, corners;
} SkidMesh;

void skidMeshBuild(SkidMesh *mesh, const Skid *skid);
/* Update the per-strip fog levels in place. Main uses mesh->indices. For a
 * positive distance limit write the surviving indices to clipped[SKID_CORNERS]. */
unsigned skidMeshView(SkidMesh *mesh, const Skid *skid, const float camera[3], int fog, int divideBy3,
                      float limit, uint16_t *clipped);

/* Reference triangle list for host comparisons. divideBy3 is the TV-camera flag
 * ([0x8c53b73c + 4*view] != 0, 0x8c03d8b4). Returns a multiple of 3. */
size_t skidTriangles(const Skid *skid, const float camera[3], int fog, int divideBy3, EffectVertex *out,
                     size_t capacity);

#endif
