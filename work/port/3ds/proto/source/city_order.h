#ifndef MSR_CITY_ORDER_H
#define MSR_CITY_ORDER_H
/* The order of the opaque city draws (queue P5): near ones first, so that what lies behind them fails the depth test
 * before it is written. Off unless render_exp.txt says "frontorder" (or the perf lab measures it): a changed order
 * changes single pixels where surfaces of two materials meet at one depth, and its worth is not measured on the
 * console yet. Portable C.
 *
 * The depth test lets the later of two equal depths win (GEQUAL), so two materials lying in one plane keep the order
 * they have in the mesh: the pins. They are found once, at load, from the triangles. */
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "city_cells.h"

/* Two triangles pin their materials when they face the same way (normals within about 11 degrees), neither lies wholly
 * further than CITY_PIN_GAP from the other's plane, and, seen along that normal, they overlap by more than
 * CITY_PIN_TOUCH. Opposite faces never meet: one of them is culled. The gap is far above what the 24-bit depth buffer
 * confuses at the distances where a surface is still more than a few pixels. */
#define CITY_PIN_GAP 0.10f
#define CITY_PIN_TOUCH 0.002f

enum { CITY_ORDER_NONE = 0xFFFF };

typedef struct {
	uint32_t batches, pins;
	uint32_t *first;        /* batches + 1: after[first[b] .. first[b+1]) must stay behind b */
	uint16_t *after;
} CityPins;

/* One draw of the view, in mesh order: material batches lo .. hi (not all of them need be in the view), and a key.
 * The smaller key is drawn first, unless a pin says otherwise. */
typedef struct { uint16_t lo, hi; uint32_t key; } CityOrderGroup;

/* batch: the material table's corner ranges, in mesh order. skip[b] != 0 leaves batch b out (the blended materials).
 * position gives a corner of the mesh. False (no memory): *pins is empty and the draws must keep mesh order. */
bool cityPinsBuild(CityPins *pins, const MeshRange *batch, uint32_t batches, const uint8_t *skip,
                   void (*position)(const void *user, uint32_t corner, float out[3]), const void *user);
void cityPinsFree(CityPins *pins);

/* mean[b]: the mean distance from eye to the box centres of the selected nodes that hold triangles of batch b,
 * weighted by the triangles each gives it; INFINITY for a batch with none. mean and weight (scratch): cells->batches
 * entries each. */
void cityOrderDistances(const CityCells *cells, const uint16_t *selected, uint32_t selectedCount, const float eye[3],
                        float *mean, float *weight);

/* The key of a distance in metres. Opaque and cut-out are not kept apart: that wrote more fragments (host count). */
uint32_t cityOrderKey(float metres);

/* order[0 .. groups) gets the group numbers in drawing order: the smallest key among those whose pinned
 * predecessors are drawn. groupOf[b] is the group that draws batch b, or CITY_ORDER_NONE (pins->batches entries).
 * scratch: 2 * groups entries. */
void cityOrderSort(const CityPins *pins, const CityOrderGroup *group, uint32_t groups, const uint16_t *groupOf,
                   uint16_t *order, uint32_t *scratch);

#endif
