/* city_select.c: see city_select.h. */
#include "city_select.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

int cityVisId(const CollisionGrid *g, float x, float z, float *height)
{
	*height = CITY_NO_ROAD;
	if (!g || !g->cells || !(g->cellSize > 0.0f)) return -1;
	const float px = x - g->originX, pz = z - g->originZ, inverse = 1.0f / g->cellSize;
	const float fx = px * inverse, fz = pz * inverse;
	/* ftrc, toward zero: the strip just below the origin falls into the first cell. */
	if (!(fx > -1.0f && fx < 32767.0f && fz > -1.0f && fz < 32767.0f)) return -1;
	const int ix = (int)fx, iz = (int)fz;
	const CollisionCell *cell = NULL;
	for (uint32_t i = 0; i < g->cellCount && !cell; i++)
		if (g->cells[i].x == ix && g->cells[i].z == iz) cell = &g->cells[i];
	int found = -1;
	for (uint32_t j = 0; cell && j < cell->count; j++) {
		const CollisionTriangle *t = &cell->triangles[j];
		const CollisionVertex *v[3];
		for (unsigned k = 0; k < 3; k++) v[k] = &g->vertices[t->index[k] & 0x7fff];
		if (v[0]->z > pz || pz > v[2]->z) continue;
		if (px < fminf(v[0]->x, fminf(v[1]->x, v[2]->x)) || px > fmaxf(v[0]->x, fmaxf(v[1]->x, v[2]->x))) continue;
		bool plus = false, minus = false;
		for (unsigned k = 0; k < 3; k++) {
			const CollisionVertex *p = v[k], *q = v[(k + 1) % 3];
			const float a = p->x - px, b = q->z - p->z, c = p->z - pz, d = q->x - p->x;
			const float ab = a * b, cd = c * d, e = ab - cd;
			plus |= e > 0.0f;
			minus |= e < 0.0f;
		}
		if (plus && minus) continue;
		float u[3], w[3];
		u[0] = v[1]->x - v[0]->x; u[1] = v[1]->y - v[0]->y; u[2] = v[1]->z - v[0]->z;
		w[0] = v[2]->x - v[0]->x; w[1] = v[2]->y - v[0]->y; w[2] = v[2]->z - v[0]->z;
		const float nx = u[1] * w[2] - u[2] * w[1], ny = u[2] * w[0] - u[0] * w[2], nz = u[0] * w[1] - u[1] * w[0];
		*height = ny != 0.0f ? v[0]->y - (nx * (px - v[0]->x) + nz * (pz - v[0]->z)) / ny : v[0]->y;
		found = t->flags;
	}
	return found;
}

int cityViewId(const CollisionGrid *grid, const float eye[3], const float car[3], bool tv)
{
	float height;
	int id = cityVisId(grid, eye[0], eye[2], &height);
	if (tv && car[1] - 3.0f > height) id = cityVisId(grid, car[0], car[2], &height);
	return id;
}

const char *cityPvsParse(CityPvs *pvs, void *file, size_t size, uint32_t cityNodes)
{
	*pvs = (CityPvs){0};
	const CityPvsHeader *h = file;
	const char *error = NULL;
	uint32_t unit = 0;
	if (!file) return "no file";
	if (size < sizeof *h + 4 || memcmp(h->magic, CITY_PVS_MAGIC, 4)) error = "not a visibility file";
	else if (h->version != CITY_PVS_VERSION || h->bytes != size - sizeof *h) error = "unknown version or size";
	else {
		memcpy(&unit, (const char *)file + sizeof *h, 4);
		if (unit != 8 && unit != 12 && unit != 16 && unit != 20) error = "unknown unit size";
	}
	uint8_t *hidden = error ? NULL : calloc(cityNodes ? cityNodes : 1, 1);
	if (!error && !hidden) error = "no memory";
	if (error) {
		free(file);
		return error;
	}
	*pvs = (CityPvs){ .block = (const uint8_t *)file + sizeof *h, .bytes = h->bytes, .hidden = hidden,
	                  .nodes = cityNodes, .id = -1 };
	return NULL;
}

void cityPvsFree(CityPvs *pvs)
{
	if (pvs->block) free((void *)(pvs->block - sizeof(CityPvsHeader)));
	free(pvs->hidden);
	*pvs = (CityPvs){0};
}

const uint8_t *cityPvsDecode(const CityPvs *pvs, const CityCells *cells, int id, int *cachedId, uint8_t *hidden)
{
	if (!pvs->block || !hidden || id == *cachedId) return hidden;
	memset(hidden, 0, pvs->nodes);
	*cachedId = id;
	uint32_t unit;
	memcpy(&unit, pvs->block, 4);
	if (id < 0 || (uint64_t)id * unit + 4 >= pvs->bytes) return hidden;
	const size_t base = 4 + (size_t)id * unit;
	/* One bit per city node in pre-order, lowest first; a hidden node's descendants use none. */
	size_t bit = 0;
	for (uint32_t node = 0; node < pvs->nodes && base + (bit >> 3) < pvs->bytes; bit++) {
		if (pvs->block[base + (bit >> 3)] >> (bit & 7) & 1) {
			hidden[node] = 1;
			node += 1u + cells->node[node].subtree;
		} else node++;
	}
	return hidden;
}

const uint8_t *cityPvsHidden(CityPvs *pvs, const CityCells *cells, int id)
{
	return cityPvsDecode(pvs, cells, id, &pvs->id, pvs->hidden);
}
