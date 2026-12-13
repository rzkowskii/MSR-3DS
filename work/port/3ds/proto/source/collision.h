#ifndef MSR_COLLISION_H
#define MSR_COLLISION_H
#include <stdbool.h>
#include <stdint.h>
#include "load_progress.h"
typedef struct { float x,y,z; } CollisionVertex;
typedef struct { uint16_t index[3], flags; } CollisionTriangle;
typedef struct { uint16_t a,b,unknownA,unknownB; } CollisionEdge;
typedef struct {
    int16_t x,z; uint32_t count; CollisionTriangle *triangles;
    uint32_t edgeCount; CollisionEdge *edges;
} CollisionCell;
typedef struct {
    uint32_t vertexCount, cellCount; float originX,originZ,cellSize;
    CollisionVertex *vertices; CollisionCell *cells;
    bool cellsInBucketOrder;
} CollisionGrid;
typedef enum {
    COLLISION_LOAD_OK, COLLISION_LOAD_MISSING, COLLISION_LOAD_INVALID, COLLISION_LOAD_IO, COLLISION_LOAD_MEMORY,
    COLLISION_LOAD_CANCELLED, COLLISION_LOAD_MISMATCH
} CollisionLoadResult;
/* A complete load replaces the previously owned grid. Failure preserves it. */
CollisionLoadResult collisionLoadGrid(CollisionGrid *grid, const char *path);
CollisionLoadResult collisionLoadGridWithProgress(CollisionGrid *grid, const char *path,
                                                  LoadContinue keepGoing, void *context);
CollisionLoadResult collisionLoadGridMatchingWithProgress(CollisionGrid *grid, const char *path,
                                                          const uint32_t *expectedHash,
                                                          LoadContinue keepGoing, void *context);
bool collisionLoad(CollisionGrid *grid, const char *path);
void collisionFree(CollisionGrid *grid);
bool collisionHeight(const CollisionGrid *grid, float x, float z, float ceiling, float *height);
/* The original's ground rule: the last triangle of the cell's list that covers x/z wins, whatever its
 * height. It keeps no road layer and has no height ceiling (qa/evidence/E9-stacked-roads.md). On a miss
 * *height is untouched, so a caller keeps its previous height. collisionHeight above (highest surface
 * under a ceiling) is for the offline tools only. */
bool collisionProbeHeight(const CollisionGrid *grid, float x, float z, float *height);
#endif
