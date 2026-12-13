/* mesh_index.c: see mesh_index.h. */
#include "mesh_index.h"
#include <stdlib.h>
#include <string.h>

typedef struct {
	float *position;
	int16_t *uv;
	uint8_t *rgba;
	uint16_t *light;
} Streams;

static uint32_t vertexHash(const Streams *s, uint32_t i)
{
	uint32_t word[5];
	memcpy(word, s->position + 3 * (size_t)i, 12);
	memcpy(word + 3, s->uv + 2 * (size_t)i, 4);
	memcpy(word + 4, s->rgba + 4 * (size_t)i, 4);
	uint32_t hash = s->light ? s->light[i] : 0;
	for (unsigned k = 0; k < 5; k++) hash = (hash ^ word[k]) * 0x9E3779B1u;
	return hash ^ (hash >> 16);
}

static bool vertexEqual(const Streams *s, uint32_t a, uint32_t b)
{
	return !memcmp(s->position + 3 * (size_t)a, s->position + 3 * (size_t)b, 12) &&
	       !memcmp(s->uv + 2 * (size_t)a, s->uv + 2 * (size_t)b, 4) &&
	       !memcmp(s->rgba + 4 * (size_t)a, s->rgba + 4 * (size_t)b, 4) &&
	       (!s->light || s->light[a] == s->light[b]);
}

static void vertexMove(const Streams *s, uint32_t to, uint32_t from)
{
	if (to == from) return;
	memcpy(s->position + 3 * (size_t)to, s->position + 3 * (size_t)from, 12);
	memcpy(s->uv + 2 * (size_t)to, s->uv + 2 * (size_t)from, 4);
	memcpy(s->rgba + 4 * (size_t)to, s->rgba + 4 * (size_t)from, 4);
	if (s->light) s->light[to] = s->light[from];
}

bool meshIndexBuild(float *position, int16_t *uv, uint8_t *rgba, uint16_t *light, uint32_t corners,
                    const MeshRange *ranges, uint32_t rangeCount, uint32_t maxPages, uint16_t *indices,
                    MeshPages *out)
{
	const Streams s = { position, uv, rgba, light };
	const MeshRange whole = { 0, corners };
	if (!ranges) { ranges = &whole; rangeCount = 1; }
	memset(out, 0, sizeof *out);
	if (!corners || corners % 3 || corners > (1u << 24) || !maxPages || maxPages > MESH_PAGES) return false;
	/* Slots hold vertex number + 1. A vertex before the current chunk counts as an empty slot, so the table is never
	 * cleared: numbers only grow. */
	uint32_t slots = 1;
	while (slots < 2 * (corners < MESH_PAGE_VERTICES ? corners : MESH_PAGE_VERTICES)) slots *= 2;
	uint32_t *table = calloc(slots, sizeof *table);
	if (!table) return false;
	uint32_t vertices = 0, corner = 0;
	bool ok = true;
	for (uint32_t r = 0; ok && r < rangeCount; r++) {
		const uint32_t end = ranges[r].first + ranges[r].count;
		ok = ranges[r].first == corner && ranges[r].count && !(ranges[r].count % 3) && ranges[r].count <= corners - corner;
		while (ok && corner < end) {
			/* One chunk: the rest of the range, or as many whole triangles as one page can hold. */
			const uint32_t start = corner, base = vertices;
			while (corner < end && vertices - base + 3 <= MESH_PAGE_VERTICES) {
				for (unsigned k = 0; k < 3; k++, corner++) {
					uint32_t slot = vertexHash(&s, corner) & (slots - 1);
					while (table[slot] > base && !vertexEqual(&s, table[slot] - 1, corner))
						slot = (slot + 1) & (slots - 1);
					if (table[slot] <= base) {
						vertexMove(&s, vertices, corner);   /* vertices <= corner: nothing unread is overwritten */
						table[slot] = ++vertices;
					}
					indices[corner] = (uint16_t)(table[slot] - 1 - base);
				}
			}
			/* Give the chunk to the current page, or open one. */
			if (!out->pages || vertices - out->pageVertex[out->pages - 1] > MESH_PAGE_VERTICES) {
				if (out->pages == maxPages) { ok = false; break; }
				out->pageCorner[out->pages] = start;
				out->pageVertex[out->pages] = base;
				out->pages++;
			}
			const uint32_t shift = base - out->pageVertex[out->pages - 1];
			for (uint32_t i = start; shift && i < corner; i++) indices[i] = (uint16_t)(indices[i] + shift);
		}
	}
	free(table);
	if (!ok || corner != corners) return false;
	out->corners = corners;
	out->vertices = vertices;
	out->pageCorner[out->pages] = corners;
	out->pageVertex[out->pages] = vertices;
	return true;
}
