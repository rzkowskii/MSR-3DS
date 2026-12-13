/* city_order.c: see city_order.h. */
#include "city_order.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PIN_COSINE 0.98f
#define BOX_UNIT (1.0f / 16.0f)       /* metres per step of the stored boxes */
#define GRID_SIDE 256
#define GRID_CELL 6.0f

/* A triangle's box, rounded outward, and where it comes from. */
typedef struct { int16_t lo[3], hi[3]; uint32_t corner; uint16_t batch; } PinTri;

typedef void (*Position)(const void *user, uint32_t corner, float out[3]);

static int16_t boxStep(float metres, bool up)
{
	const float steps = up ? ceilf(metres / BOX_UNIT) : floorf(metres / BOX_UNIT);
	return (int16_t)(steps < -32767.0f ? -32767.0f : steps > 32767.0f ? 32767.0f : steps);
}

static bool unitNormal(const float p[3][3], float n[3])
{
	float a[3], b[3];
	for (unsigned k = 0; k < 3; k++) {
		a[k] = p[1][k] - p[0][k];
		b[k] = p[2][k] - p[0][k];
	}
	n[0] = a[1] * b[2] - a[2] * b[1];
	n[1] = a[2] * b[0] - a[0] * b[2];
	n[2] = a[0] * b[1] - a[1] * b[0];
	const float length = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
	if (!(length > 0.0f) || !isfinite(length)) return false;
	for (unsigned k = 0; k < 3; k++) n[k] /= length;
	return true;
}

/* Does b lie wholly to one side of a's plane, further than the gap? */
static bool apart(const float a[3][3], const float n[3], const float b[3][3])
{
	float low = INFINITY, high = -INFINITY;
	for (unsigned v = 0; v < 3; v++) {
		float d = 0.0f;
		for (unsigned k = 0; k < 3; k++) d += n[k] * (b[v][k] - a[0][k]);
		low = fminf(low, d);
		high = fmaxf(high, d);
	}
	return low > CITY_PIN_GAP || high < -CITY_PIN_GAP;
}

/* Separating axis test of the two triangles seen along the axis: true when one of the edge normals of either shows an
 * overlap of CITY_PIN_TOUCH or less. */
static bool separated(const float a[3][3], const float b[3][3], unsigned axis)
{
	const unsigned u = (axis + 1) % 3, w = (axis + 2) % 3;
	const float (*tri[2])[3] = {a, b};
	for (unsigned t = 0; t < 2; t++)
		for (unsigned e = 0; e < 3; e++) {
			const float *from = tri[t][e], *to = tri[t][(e + 1) % 3];
			float x = to[w] - from[w], y = from[u] - to[u];
			const float length = sqrtf(x * x + y * y);
			if (!(length > 0.0f)) continue;
			x /= length;
			y /= length;
			float low[2] = {INFINITY, INFINITY}, high[2] = {-INFINITY, -INFINITY};
			for (unsigned s = 0; s < 2; s++)
				for (unsigned v = 0; v < 3; v++) {
					const float d = x * tri[s][v][u] + y * tri[s][v][w];
					low[s] = fminf(low[s], d);
					high[s] = fmaxf(high[s], d);
				}
			if (fminf(high[0], high[1]) - fmaxf(low[0], low[1]) <= CITY_PIN_TOUCH) return true;
		}
	return false;
}

static bool coincide(const PinTri *x, const PinTri *y, Position position, const void *user)
{
	float a[3][3], b[3][3], na[3], nb[3];
	for (unsigned v = 0; v < 3; v++) {
		position(user, x->corner + v, a[v]);
		position(user, y->corner + v, b[v]);
	}
	if (!unitNormal(a, na) || !unitNormal(b, nb)) return false;
	if (na[0] * nb[0] + na[1] * nb[1] + na[2] * nb[2] < PIN_COSINE) return false;
	if (apart(a, na, b) || apart(b, nb, a)) return false;
	unsigned axis = 0;
	for (unsigned k = 1; k < 3; k++)
		if (fabsf(na[k]) > fabsf(na[axis])) axis = k;
	return !separated(a, b, axis);
}

typedef struct { float origin[2], size; int nx, nz; } Grid;

static int cellAt(const Grid *g, int16_t step, unsigned side)
{
	const int count = side ? g->nz : g->nx;
	const int at = (int)(((float)step * BOX_UNIT - g->origin[side]) / g->size);
	return at < 0 ? 0 : at >= count ? count - 1 : at;
}

bool cityPinsBuild(CityPins *pins, const MeshRange *batch, uint32_t batches, const uint8_t *skip, Position position,
                   const void *user)
{
	*pins = (CityPins){0};
	if (!batches || batches > CITY_ORDER_NONE) return false;
	size_t total = 0;
	for (uint32_t b = 0; b < batches; b++)
		if (!skip[b]) total += batch[b].count / 3;
	PinTri *tri = malloc((total ? total : 1) * sizeof *tri);
	uint8_t *found = calloc(((size_t)batches * batches + 7) / 8, 1);
	uint32_t *start = NULL, *entry = NULL;
	bool ok = tri && found;
	/* The triangles and the grid over x and z. */
	size_t count = 0;
	float low[2] = {INFINITY, INFINITY}, high[2] = {-INFINITY, -INFINITY};
	for (uint32_t b = 0; ok && b < batches; b++) {
		if (skip[b]) continue;
		for (uint32_t c = batch[b].first; c + 2 < batch[b].first + batch[b].count; c += 3) {
			float p[3][3];
			for (unsigned v = 0; v < 3; v++) position(user, c + v, p[v]);
			PinTri *t = &tri[count++];
			t->corner = c;
			t->batch = (uint16_t)b;
			for (unsigned k = 0; k < 3; k++) {
				const float mn = fminf(p[0][k], fminf(p[1][k], p[2][k])), mx = fmaxf(p[0][k], fmaxf(p[1][k], p[2][k]));
				t->lo[k] = boxStep(mn, false);
				t->hi[k] = boxStep(mx, true);
				if (k != 1) {
					low[k / 2] = fminf(low[k / 2], (float)t->lo[k] * BOX_UNIT);
					high[k / 2] = fmaxf(high[k / 2], (float)t->hi[k] * BOX_UNIT);
				}
			}
		}
	}
	Grid g = { .origin = {low[0], low[1]}, .size = GRID_CELL, .nx = 1, .nz = 1 };
	if (ok && count) {
		g.size = fmaxf(GRID_CELL, fmaxf(high[0] - low[0], high[1] - low[1]) / (GRID_SIDE - 1));
		g.nx = 1 + (int)((high[0] - low[0]) / g.size);
		g.nz = 1 + (int)((high[1] - low[1]) / g.size);
	}
	if (ok) ok = (start = calloc((size_t)g.nx * g.nz + 1, sizeof *start)) != NULL;
	/* Twice over the triangles: count per cell, then fill. */
	for (unsigned pass = 0; ok && pass < 2; pass++) {
		for (size_t i = 0; i < count; i++) {
			const PinTri *t = &tri[i];
			for (int z = cellAt(&g, t->lo[2], 1); z <= cellAt(&g, t->hi[2], 1); z++)
				for (int x = cellAt(&g, t->lo[0], 0); x <= cellAt(&g, t->hi[0], 0); x++) {
					const size_t c = (size_t)z * g.nx + x;
					if (!pass) start[c + 1]++;
					else entry[start[c]++] = (uint32_t)i;
				}
		}
		if (!pass) {
			for (size_t c = 0; c < (size_t)g.nx * g.nz; c++) start[c + 1] += start[c];
			const size_t entries = start[(size_t)g.nx * g.nz];
			ok = (entry = malloc((entries ? entries : 1) * sizeof *entry)) != NULL;
		}
	}
	/* Filling moved each start to its cell's end: the cell before starts where this one did. */
	const int reach = (int)(CITY_PIN_GAP / BOX_UNIT) + 1;
	for (size_t c = 0; ok && c < (size_t)g.nx * g.nz; c++) {
		const uint32_t from = c ? start[c - 1] : 0, to = start[c];
		for (uint32_t i = from; i < to; i++) {
			const PinTri *a = &tri[entry[i]];
			for (uint32_t j = i + 1; j < to; j++) {
				const PinTri *b = &tri[entry[j]];
				if (a->batch == b->batch) continue;
				/* Entries are in batch order: a's batch is the earlier one. */
				const size_t bit = (size_t)a->batch * batches + b->batch;
				if (found[bit / 8] & 1u << bit % 8) continue;
				if (a->lo[0] > b->hi[0] + reach || b->lo[0] > a->hi[0] + reach || a->lo[1] > b->hi[1] + reach ||
				    b->lo[1] > a->hi[1] + reach || a->lo[2] > b->hi[2] + reach || b->lo[2] > a->hi[2] + reach) continue;
				/* A pair shares several cells: only the one holding the later of the two box starts looks. */
				const int16_t atX = a->lo[0] > b->lo[0] ? a->lo[0] : b->lo[0];
				const int16_t atZ = a->lo[2] > b->lo[2] ? a->lo[2] : b->lo[2];
				if ((size_t)cellAt(&g, atZ, 1) * g.nx + cellAt(&g, atX, 0) != c) continue;
				if (!coincide(a, b, position, user)) continue;
				found[bit / 8] |= (uint8_t)(1u << bit % 8);
				pins->pins++;
			}
		}
	}
	if (ok) {
		pins->batches = batches;
		pins->first = malloc(((size_t)batches + 1) * sizeof *pins->first);
		pins->after = malloc((pins->pins ? pins->pins : 1) * sizeof *pins->after);
		ok = pins->first && pins->after;
	}
	if (ok) {
		uint32_t at = 0;
		for (uint32_t a = 0; a < batches; a++) {
			pins->first[a] = at;
			for (uint32_t b = a + 1; b < batches; b++) {
				const size_t bit = (size_t)a * batches + b;
				if (found[bit / 8] & 1u << bit % 8) pins->after[at++] = (uint16_t)b;
			}
		}
		pins->first[batches] = at;
	}
	free(tri);
	free(found);
	free(start);
	free(entry);
	if (!ok) cityPinsFree(pins);
	return ok;
}

void cityPinsFree(CityPins *pins)
{
	free(pins->first);
	free(pins->after);
	*pins = (CityPins){0};
}

void cityOrderDistances(const CityCells *cells, const uint16_t *selected, uint32_t selectedCount, const float eye[3],
                        float *mean, float *weight)
{
	for (uint32_t b = 0; b < cells->batches; b++) mean[b] = weight[b] = 0.0f;
	for (uint32_t s = 0; s < selectedCount; s++) {
		const CellNode *n = &cells->node[selected[s]];
		float square = 0.0f;
		for (unsigned k = 0; k < 3; k++) square += (eye[k] - n->c[k]) * (eye[k] - n->c[k]);
		const float distance = sqrtf(square);
		for (uint32_t r = n->firstRange; r < n->firstRange + n->rangeCount; r++) {
			const uint16_t batch = cells->range[r].batch;
			mean[batch] += distance * cells->range[r].tris;
			weight[batch] += cells->range[r].tris;
		}
	}
	for (uint32_t b = 0; b < cells->batches; b++) mean[b] = weight[b] > 0.0f ? mean[b] / weight[b] : INFINITY;
}

uint32_t cityOrderKey(float metres)
{
	const float sixteenths = metres > 0.0f ? metres * 16.0f : 0.0f;
	return (sixteenths < 16777215.0f ? (uint32_t)sixteenths : 16777215u);
}

static bool before(const CityOrderGroup *group, uint32_t a, uint32_t b)
{
	return group[a].key < group[b].key || (group[a].key == group[b].key && a < b);
}

static void push(const CityOrderGroup *group, uint32_t *heap, uint32_t *size, uint32_t g)
{
	uint32_t at = (*size)++;
	while (at && before(group, g, heap[(at - 1) / 2])) {
		heap[at] = heap[(at - 1) / 2];
		at = (at - 1) / 2;
	}
	heap[at] = g;
}

static uint32_t pop(const CityOrderGroup *group, uint32_t *heap, uint32_t *size)
{
	const uint32_t top = heap[0], last = heap[--*size];
	uint32_t at = 0;
	for (;;) {
		uint32_t child = 2 * at + 1;
		if (child >= *size) break;
		if (child + 1 < *size && before(group, heap[child + 1], heap[child])) child++;
		if (!before(group, heap[child], last)) break;
		heap[at] = heap[child];
		at = child;
	}
	heap[at] = last;
	return top;
}

/* Adds step to the wait count of every group pinned behind group g, and queues those that no longer wait. */
static void behind(const CityPins *pins, const CityOrderGroup *group, uint32_t g, const uint16_t *groupOf,
                   uint32_t *waits, int step, uint32_t *heap, uint32_t *size)
{
	for (uint32_t b = group[g].lo; b <= group[g].hi; b++) {
		if (groupOf[b] != g) continue;
		for (uint32_t p = pins->first[b]; p < pins->first[b + 1]; p++) {
			const uint16_t other = groupOf[pins->after[p]];
			if (other == CITY_ORDER_NONE || other == g) continue;
			waits[other] += (uint32_t)step;
			if (step < 0 && !waits[other]) push(group, heap, size, other);
		}
	}
}

void cityOrderSort(const CityPins *pins, const CityOrderGroup *group, uint32_t groups, const uint16_t *groupOf,
                   uint16_t *order, uint32_t *scratch)
{
	uint32_t *waits = scratch, *heap = scratch + groups, size = 0;
	memset(waits, 0, groups * sizeof *waits);
	for (uint32_t g = 0; g < groups; g++) behind(pins, group, g, groupOf, waits, 1, heap, &size);
	for (uint32_t g = 0; g < groups; g++)
		if (!waits[g]) push(group, heap, &size, g);
	uint32_t done = 0;
	while (size) {
		const uint32_t g = pop(group, heap, &size);
		order[done++] = (uint16_t)g;
		behind(pins, group, g, groupOf, waits, -1, heap, &size);
	}
	/* Pins point from earlier batches to later ones, so there is no cycle; were the groups not in mesh order, the
	 * rest keeps its order rather than being dropped. */
	for (uint32_t g = 0; g < groups && done < groups; g++)
		if (waits[g]) order[done++] = (uint16_t)g;
}
