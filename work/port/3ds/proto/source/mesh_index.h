#ifndef MSR_MESH_INDEX_H
#define MSR_MESH_INDEX_H
/* Indexes a de-indexed triangle list with 16-bit indices (qa/integration/tracks/T1-design-P2-P7.md section 3).
 * Corner i stays index i, so every first/count range of the corner stream stays valid. Corners are merged only when
 * all their bytes are equal, and only inside one range (a material batch). Indices are local to a page of at most
 * 65,536 vertices; a range starts a new page when it does not fit the current one, and is cut between two triangles
 * only when it alone is larger than a page. Portable C. */
#include <stdbool.h>
#include <stdint.h>

#define MESH_PAGE_VERTICES 65536u
enum { MESH_PAGES = 8 };

typedef struct { uint32_t first, count; } MeshRange;

typedef struct {
	uint32_t corners, vertices, pages;
	uint32_t pageCorner[MESH_PAGES + 1];   /* first corner of each page; [pages] = corners */
	uint32_t pageVertex[MESH_PAGES + 1];   /* first vertex of each page; [pages] = vertices */
} MeshPages;

/* The vertex streams, one entry per corner on entry: position (3 floats), uv (2 s16), colour (4 bytes) and an
 * optional light index. On success they are compacted in place to out->vertices entries, in page order, and indices
 * (one per corner) is filled. ranges cover the corners without gaps, each a whole number of triangles; NULL means one
 * range. maxPages limits the result (1 for meshes whose vertex buffer cannot be split). On failure (bad ranges, no
 * memory, too many pages) the streams are partly rewritten and must be discarded. */
bool meshIndexBuild(float *position, int16_t *uv, uint8_t *rgba, uint16_t *light, uint32_t corners,
                    const MeshRange *ranges, uint32_t rangeCount, uint32_t maxPages, uint16_t *indices,
                    MeshPages *out);

/* The page that holds a corner. */
static inline uint32_t meshPageOf(const MeshPages *m, uint32_t corner)
{
	uint32_t page = 0;
	while (page + 1 < m->pages && corner >= m->pageCorner[page + 1]) page++;
	return page;
}

#endif
