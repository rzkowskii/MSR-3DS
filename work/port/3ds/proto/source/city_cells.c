/* city_cells.c: see city_cells.h. */
#include "city_cells.h"
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static const char *checkCells(const CellsHeader *h, size_t size, uint32_t corners, uint32_t meshFnv,
                              uint32_t materialsCrc, uint32_t batches)
{
	if (size < sizeof *h || memcmp(h->magic, CITY_CELLS_MAGIC, 4)) return "not a city cell file";
	if (h->version != CITY_CELLS_VERSION || h->headerBytes != sizeof *h) return "unknown version";
	if (h->corners != corners || h->meshFnv != meshFnv) return "made for another city mesh";
	if (h->batches != batches || h->materialsCrc != materialsCrc) return "made for another material table";
	if (!h->nodes || h->nodes > UINT16_MAX || h->cityNodes > h->nodes || h->ranges > corners / 3) return "bad counts";
	if (size != sizeof *h + (size_t)h->nodes * sizeof(CellNode) + (size_t)h->ranges * sizeof(CellRange) + h->batches)
		return "wrong size";
	return NULL;
}

static const char *checkTree(const CityCells *c, const MeshRange *batch, uint32_t *next)
{
	uint32_t at = 0;
	for (uint32_t i = 0; i < c->nodes; i++) {
		const CellNode *n = &c->node[i];
		if (n->subtree >= c->nodes - i || n->firstRange != at || n->rangeCount > c->ranges - at) return "bad node";
		for (unsigned k = 0; k < 3; k++)
			if (!isfinite(n->c[k]) || !isfinite(n->h[k]) || n->h[k] < 0.0f) return "bad node box";
		at += n->rangeCount;
	}
	if (at != c->ranges) return "ranges outside the tree";
	for (uint32_t b = 0; b < c->batches; b++) next[b] = batch[b].first;
	/* Inside one batch the ranges come in corner order, so each must start where the batch's last one ended. */
	for (uint32_t r = 0; r < c->ranges; r++) {
		const CellRange *range = &c->range[r];
		const uint32_t b = range->batch, count = 3u * range->tris;
		if (b >= c->batches || !count || range->firstCorner != next[b] ||
		    count > batch[b].first + batch[b].count - next[b]) return "ranges do not tile the materials";
		next[b] += count;
	}
	for (uint32_t b = 0; b < c->batches; b++)
		if (next[b] != batch[b].first + batch[b].count) return "a material is not covered";
	return NULL;
}

const char *cityCellsParse(CityCells *cells, void *file, size_t size, uint32_t corners, uint32_t meshFnv,
                           uint32_t materialsCrc, const MeshRange *batch, uint32_t batches)
{
	*cells = (CityCells){0};
	if (!file) return "no file";
	const CellsHeader *h = file;
	const char *error = checkCells(h, size, corners, meshFnv, materialsCrc, batches);
	CityCells c = { .file = file };
	uint32_t *next = NULL;
	if (!error) {
		c.node = (const CellNode *)((const char *)file + sizeof *h);
		c.range = (const CellRange *)(c.node + h->nodes);
		c.vramRank = (const uint8_t *)(c.range + h->ranges);
		c.nodes = h->nodes;
		c.ranges = h->ranges;
		c.batches = h->batches;
		next = malloc((batches ? batches : 1) * sizeof *next);
		c.spanCapacity = c.ranges ? c.ranges : 1;
		c.span = malloc((size_t)c.spanCapacity * sizeof *c.span);
		error = next && c.span ? checkTree(&c, batch, next) : "no memory";
	}
	free(next);
	if (error) {
		free(c.span);
		free(file);
	} else *cells = c;
	return error;
}

void cityCellsFree(CityCells *cells)
{
	free(cells->run);
	free(cells->runFirst);
	free(cells->span);
	free(cells->file);
	*cells = (CityCells){0};
}

/* The precision margin of drawBoundsOutside (render_bounds.c) for this box. */
static float nodeMargin(const CellNode *n, float eyeScale)
{
	float scale = 0.0f;
	for (unsigned k = 0; k < 3; k++) scale = fmaxf(scale, fabsf(n->c[k]) + n->h[k]);
	return 0.05f + (scale + eyeScale) * (1.0f / 1024.0f);
}

/* One triangle's plane relative to centre, and one over its smallest height. Returns the direction class of its normal: 0 to 5 by the largest axis and
 * its sign, 6 for a sliver whose normal float arithmetic cannot trust, -1 for no area at all (it draws nothing). */
static int trianglePlane(const float p[3][3], const float centre[3], float unit[3], float *d, float *thin)
{
	float a[3], b[3], e[3];
	for (unsigned k = 0; k < 3; k++) {
		a[k] = p[1][k] - p[0][k];
		b[k] = p[2][k] - p[0][k];
		e[k] = p[2][k] - p[1][k];
	}
	const float n[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
	const float square = n[0] * n[0] + n[1] * n[1] + n[2] * n[2];
	if (square == 0.0f) return -1;
	const float edge = fmaxf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2],
	                         fmaxf(b[0] * b[0] + b[1] * b[1] + b[2] * b[2], e[0] * e[0] + e[1] * e[1] + e[2] * e[2]));
	/* Height under a thousandth of the longest edge. */
	if (!(square > 1e-6f * edge * edge)) return 6;
	const float inverse = 1.0f / sqrtf(square);
	/* |n| is twice the area: the smallest height is |n| over the longest edge. */
	*thin = sqrtf(edge) * inverse;
	unsigned axis = 0;
	*d = 0.0f;
	for (unsigned k = 0; k < 3; k++) {
		unit[k] = n[k] * inverse;
		*d += unit[k] * (p[0][k] - centre[k]);
		if (fabsf(unit[k]) > fabsf(unit[axis])) axis = k;
	}
	return (int)(2 * axis) + (unit[axis] < 0.0f);
}

enum { MAX_RUN_TRIS = 12 };

typedef struct {
	CellRun *data;
	uint32_t count, capacity;
} RunBuffer;

static bool pushRun(RunBuffer *buf, const CellRun *r)
{
	if (buf->count == buf->capacity) {
		if (buf->capacity > UINT32_MAX / 2) return false;
		const uint32_t next = buf->capacity >= 2 ? buf->capacity + buf->capacity / 2u : 64u;
		if ((size_t)next > SIZE_MAX / sizeof *buf->data) return false;
		CellRun *grown = realloc(buf->data, (size_t)next * sizeof *buf->data);
		if (!grown) return false;
		buf->data = grown;
		buf->capacity = next;
	}
	buf->data[buf->count++] = *r;
	return true;
}

/* Splits one range into normal-direction runs and appends them to buf in a single pass. */
static bool splitRange(const CellRange *range, const float centre[3],
                       void (*position)(const void *user, uint32_t corner, float out[3]), const void *user,
                       RunBuffer *buf)
{
	bool have = false;
	int open = -1;               /* class of the run being built */
	CellRun r = {0};
	for (uint32_t t = 0; t < range->tris; t++) {
		float p[3][3], unit[3], d = 0.0f, thin = 0.0f;
		for (unsigned k = 0; k < 3; k++) position(user, range->firstCorner + 3 * t + k, p[k]);
		const int class = trianglePlane(p, centre, unit, &d, &thin);
		/* A triangle with no area stays with whatever run is open. */
		/* Long walls and stretches of road can share a normal while crossing both
		 * screen edges. Bound their runs so whole sections can leave the view. */
		if (!have || r.tris >= MAX_RUN_TRIS || (class >= 0 && open >= 0 && class != open)) {
			if (have && !pushRun(buf, &r)) return false;
			have = true;
			open = -1;
			r = (CellRun){ .tris = 0, .normal = {{127, -127}, {127, -127}, {127, -127}}, .dmin = FLT_MAX };
		}
		for (unsigned k = 0; k < 3; k++) {
			float lo = r.tris ? r.box[k][0] : p[0][k];
			float hi = r.tris ? r.box[k][1] : p[0][k];
			for (unsigned v = 0; v < 3; v++) {
				if (p[v][k] < lo) lo = p[v][k];
				if (p[v][k] > hi) hi = p[v][k];
			}
			r.box[k][0] = lo;
			r.box[k][1] = hi;
		}
		r.tris++;
		if (class < 0) continue;
		open = class;
		if (class == 6) {
			r.dmin = -FLT_MAX;     /* never skipped */
			continue;
		}
		for (unsigned k = 0; k < 3; k++) {
			const float scaled = unit[k] * 127.0f;
			const int low = (int)floorf(scaled), high = (int)ceilf(scaled);
			if (low < r.normal[k][0]) r.normal[k][0] = (int8_t)(low < -127 ? -127 : low);
			if (high > r.normal[k][1]) r.normal[k][1] = (int8_t)(high > 127 ? 127 : high);
		}
		r.dmin = fminf(r.dmin, d);
		r.thin = fmaxf(r.thin, thin);
	}
	if (have && !pushRun(buf, &r)) return false;
	return true;
}

bool cityCellsBuildRuns(CityCells *cells, const uint8_t *skip,
                        void (*position)(const void *user, uint32_t corner, float out[3]), const void *user)
{
	if (!cells->file) return false;
	uint32_t *first = malloc(((size_t)cells->ranges + 1) * sizeof *first);
	/* Reserve for four normal groups per range plus the cuts in long runs.
	 * No mesh can need more than one run per triangle. Grow by half if needed. */
	const uint32_t triangles = ((const CellsHeader *)cells->file)->corners / 3u;
	const uint64_t estimate = (uint64_t)cells->ranges * 4u + 64u + triangles / MAX_RUN_TRIS;
	const uint32_t initial = estimate < triangles ? (uint32_t)estimate : triangles;
	RunBuffer buf = { .capacity = initial ? initial : 1u };
	if (first && (size_t)buf.capacity <= SIZE_MAX / sizeof *buf.data)
		buf.data = malloc((size_t)buf.capacity * sizeof *buf.data);
	bool ok = first && buf.data;
	uint32_t spanCapacity = cells->ranges ? cells->ranges : 1;
	/* Single pass over the tree: avoids running trianglePlane/sqrtf twice per city triangle at race load. */
	for (uint32_t i = 0; ok && i < cells->nodes; i++) {
		const CellNode *n = &cells->node[i];
		for (uint32_t r = n->firstRange; ok && r < n->firstRange + n->rangeCount; r++) {
			first[r] = buf.count;
			if (!skip[cells->range[r].batch])
				ok = splitRange(&cells->range[r], n->c, position, user, &buf);
			/* Adjacent visible runs join. Alternating visible/hidden is the worst case:
			 * ceil(runs / 2) spans. Reserve one per range even without a viewer. */
			const uint32_t runs = buf.count - first[r];
			if (runs > 0) spanCapacity += (runs - 1) / 2;
		}
	}
	if (ok) first[cells->ranges] = buf.count;
	const uint32_t total = buf.count;
	/* The two scratch arrays overlap at load. Return unused run storage first. */
	if (ok && total < buf.capacity) {
		CellRun *shrunk = realloc(buf.data, (size_t)(total ? total : 1u) * sizeof *shrunk);
		if (shrunk) buf.data = shrunk;
	}
	CellSpan *span = ok && (size_t)spanCapacity <= SIZE_MAX / sizeof *span
	                     ? malloc((size_t)spanCapacity * sizeof *span) : NULL;
	if (!ok || !span) {
		free(first);
		free(buf.data);
		free(span);
		return false;
	}
	free(cells->run);
	free(cells->runFirst);
	free(cells->span);
	cells->run = buf.data;
	cells->runFirst = first;
	cells->span = span;
	cells->spanCapacity = spanCapacity;
	cells->runs = total;
	return true;
}

void cityCellsKeepBothSides(CityCells *cells, const uint8_t *twoSided)
{
	if (!cells->run || !cells->runFirst || !twoSided) return;
	for (uint32_t r = 0; r < cells->ranges; r++) {
		if (!twoSided[cells->range[r].batch]) continue;
		for (uint32_t i = cells->runFirst[r]; i < cells->runFirst[r + 1]; i++)
			cells->run[i].dmin = -FLT_MAX;
	}
}

static bool boxOutside(const CellNode *n, const float plane[CITY_CELL_PLANES][4], float eyeScale)
{
	const float margin = nodeMargin(n, eyeScale);
	for (unsigned p = 0; p < CITY_CELL_PLANES; p++) {
		const float *v = plane[p];
		const float furthest = v[0] * n->c[0] + v[1] * n->c[1] + v[2] * n->c[2] + v[3] +
		                       fabsf(v[0]) * n->h[0] + fabsf(v[1]) * n->h[1] + fabsf(v[2]) * n->h[2];
		if (furthest < -margin && isfinite(furthest)) return true;
	}
	return false;
}

/* The distance cube of 0x8c093bb4, with the class factors of 0x8c11477c (main) or 0x8c114794 (mirror). */
static bool beyondFar(const CellNode *n, const CellCut *cut)
{
	static const float defaultFactor[6] = {1.0f, 1.5f, 3.5f, 0.35f, 10.0f, 1.5f};
	if (!(cut->far > 0.0f)) return false;
	const float *factor = cut->factor ? cut->factor : defaultFactor;
	const float reach = cut->far * factor[n->klass < 6u ? n->klass : 4u];
	for (unsigned k = 0; k < 3; k++)
		/* 0.001: the original recomputes the boxes at load, up to 0.000122 off (E13). */
		if (fabsf(n->c[k] - cut->eye[k]) > n->h[k] + reach + 0.001f) return true;
	return false;
}

uint32_t cityCellsSelectCut(const CityCells *cells, const float plane[CITY_CELL_PLANES][4], float eyeScale,
                            const CellCut *cut, uint16_t *out)
{
	uint32_t count = 0, top = 0;
	for (uint32_t i = 0; i < cells->nodes;) {
		const CellNode *n = &cells->node[i];
		const bool isTop = i == top;
		if (isTop) top = i + 1u + n->subtree;
		const bool city = n->kind == CITY_CELL_CITY;
		if ((cut && cut->hidden && city && cut->hidden[i]) ||
		    (!(isTop && city) && ((cut && beyondFar(n, cut)) || boxOutside(n, plane, eyeScale)))) {
			i += 1u + n->subtree;
			continue;
		}
		if (n->rangeCount) out[count++] = (uint16_t)i;
		i++;
	}
	return count;
}

uint32_t cityCellsSelect(const CityCells *cells, const float plane[CITY_CELL_PLANES][4], float eyeScale, uint16_t *out)
{
	return cityCellsSelectCut(cells, plane, eyeScale, NULL, out);
}

/* A plane picks the same corner of every run's box. Cache those three
 * choices once per view to avoid testing signs in the inner loop. */
typedef struct {
	const float *v;
	uint8_t side[3];
} RunPlane;

/* A node that crosses a screen edge can cover a whole street. Only test
 * individual runs against the planes that could still exclude something.
 * Keep the node's full precision margin even for a very small run. */
static unsigned crossingPlanes(const CellNode *node, const RunPlane *plane, float margin, const RunPlane **out)
{
	unsigned count = 0;
	for (unsigned i = 0; i < CITY_CELL_PLANES; i++) {
		const float *v = plane[i].v;
		float nearest = v[0] * node->c[0] + v[1] * node->c[1] + v[2] * node->c[2] + v[3]
		                - fabsf(v[0]) * node->h[0] - fabsf(v[1]) * node->h[1] - fabsf(v[2]) * node->h[2];
		if (nearest < -margin) out[count++] = &plane[i];
	}
	return count;
}

static inline bool runOutside(const CellRun *run, const RunPlane *const *planes, unsigned count, float margin)
{
	for (unsigned i = 0; i < count; i++) {
		const float *v = planes[i]->v;
		const uint8_t *side = planes[i]->side;
		float farthest = v[3];
		farthest += v[0] * run->box[0][side[0]];
		farthest += v[1] * run->box[1][side[1]];
		farthest += v[2] * run->box[2][side[2]];
		if (farthest < -margin && isfinite(farthest)) return true;
	}
	return false;
}

bool cityCellsPlanInto(const CityCells *cells, const uint16_t *selected, uint32_t selectedCount, const uint8_t *skip,
                       const CellViewer *viewer, uint32_t capacity, CellSpan *spanOut, uint32_t *spansOut,
                       uint32_t *first, uint32_t *count, uint32_t *backCorners)
{
	*spansOut = 0;
	memset(count, 0, cells->batches * sizeof *count);
	const bool backFaces = viewer && cells->run && viewer->focal > 0.0f;
	RunPlane planes[CITY_CELL_PLANES];
	if (backFaces && viewer->plane) {
		for (unsigned i = 0; i < CITY_CELL_PLANES; i++) {
			planes[i].v = viewer->plane[i];
			for (unsigned k = 0; k < 3; k++) planes[i].side[k] = viewer->plane[i][k] < 0 ? 0 : 1;
		}
	}
	uint32_t spans = 0;
	for (uint32_t s = 0; s < selectedCount; s++) {
		const CellNode *n = &cells->node[selected[s]];
		float e[3] = {0}, margin = 0.0f, needed = 0.0f;
		const RunPlane *clip[CITY_CELL_PLANES];
		unsigned side[3];
		unsigned crossing = 0;
		if (backFaces) {
			float farthest = 0.0f;      /* squared distance to the box's farthest point */
			for (unsigned k = 0; k < 3; k++) {
				const float to = viewer->eye[k] - n->c[k], reach = fabsf(to) + n->h[k];
				e[k] = to * (1.0f / 127.0f);
				side[k] = e[k] < 0 ? 0 : 1;
				farthest += reach * reach;
			}
			margin = nodeMargin(n, viewer->scale);
			if (viewer->plane) crossing = crossingPlanes(n, planes, margin, clip);
			/* A triangle of height h seen from d behind its plane is at least h * d * focal / farthest wide. */
			needed = farthest * (CELL_THIN_PIXELS / viewer->focal);
		}
		for (uint32_t r = n->firstRange; r < n->firstRange + n->rangeCount; r++) {
			const CellRange *range = &cells->range[r];
			const uint16_t batch = range->batch;
			if (skip[batch]) continue;
			if (!backFaces) {
				if (spans >= cells->spanCapacity) return false;
				spanOut[spans++] = (CellSpan){range->firstCorner, 3u * range->tris, 0, batch};
				count[batch] += 3u * range->tris;
				continue;
			}
			uint32_t corner = range->firstCorner;
			bool joined = false;       /* the last span ends at corner */
			for (uint32_t i = cells->runFirst[r]; i < cells->runFirst[r + 1]; i++) {
				const CellRun *run = &cells->run[i];
				const uint32_t size = 3u * run->tris;
				/* The largest eye . normal the bounds allow, less the nearest plane. */
				float most = -run->dmin;
				most += run->normal[0][side[0]] * e[0];
				most += run->normal[1][side[1]] * e[1];
				most += run->normal[2][side[2]] * e[2];
				if (most < -margin && -most > needed * run->thin) {
					if (backCorners) *backCorners += size;
					joined = false;
				} else if (crossing && runOutside(run, clip, crossing, margin)) {
					if (viewer->outsideCorners) *viewer->outsideCorners += size;
					joined = false;
				} else {
					if (joined) spanOut[spans - 1].count += size;
					else {
						if (spans >= cells->spanCapacity) return false;
						spanOut[spans++] = (CellSpan){corner, size, 0, batch};
					}
					count[batch] += size;
					joined = true;
				}
				corner += size;
			}
		}
	}
	uint32_t total = 0;
	for (uint32_t b = 0; b < cells->batches; b++) {
		first[b] = total;
		total += count[b];
	}
	if (total > capacity) return false;
	/* first[] serves as each batch's write position, then is wound back. */
	for (uint32_t s = 0; s < spans; s++) {
		CellSpan *span = &spanOut[s];
		span->to = first[span->batch];
		first[span->batch] += span->count;
	}
	for (uint32_t b = 0; b < cells->batches; b++) first[b] -= count[b];
	*spansOut = spans;
	return true;
}

bool cityCellsPlan(CityCells *cells, const uint16_t *selected, uint32_t selectedCount, const uint8_t *skip,
                   const CellViewer *viewer, uint32_t capacity, uint32_t *first, uint32_t *count,
                   uint32_t *backCorners)
{
	return cityCellsPlanInto(cells, selected, selectedCount, skip, viewer, capacity, cells->span, &cells->spans,
	                         first, count, backCorners);
}

/* One history per view. The GPU buffer is append-only until the next changed set won't fit.
 * Keep only the previous view's source intervals, in reverse lists per material. Compare the
 * intervals themselves: an equal count, bounding box or hash would not identify the triangles.
 * No address in the index buffer is read or written here (the planner can run on core 2). */
enum { HISTORY_SPANS = 2048 };
typedef struct { uint32_t first, count, previous; } SavedSpan;
typedef struct { uint32_t end, tail; } SavedBatch;
struct CellHistory {
	uint32_t batches, capacity, used;
	SavedSpan saved[HISTORY_SPANS];
	SavedBatch batch[];
};

CellHistory *cityCellsHistory(uint32_t batches, uint32_t capacity)
{
	if (!batches || batches > UINT16_MAX || !capacity) return NULL;
	CellHistory *h = calloc(1, sizeof *h + batches * sizeof *h->batch);
	if (h) {
		h->batches = batches;
		h->capacity = capacity;
	}
	return h;
}

void cityCellsDiscard(CellHistory *h)
{
	if (h) h->used = 0;
}

MeshRange cityCellsReuse(CellHistory *h, CellSpan *span, uint32_t *spans,
                         uint32_t *first, const uint32_t *count, uint32_t total)
{
	if (!h) return (MeshRange){0, total};
	if (!total || *spans > HISTORY_SPANS) {
		/* This view still draws through the original complete plan. */
		h->used = 0;
		return (MeshRange){0, total};
	}
	uint32_t start = h->used;
	if (start) {
		/* The tail is one-based, zero when exhausted. An extra span on either side
		 * disqualifies a material, even if all the other spans match. */
		for (uint32_t i = *spans; i; i--) {
			const CellSpan *s = &span[i - 1];
			SavedBatch *b = &h->batch[s->batch];
			if (b->tail == UINT32_MAX) continue;
			const SavedSpan *p = b->tail ? &h->saved[b->tail - 1] : NULL;
			b->tail = p && p->first == s->first && p->count == s->count ? p->previous : UINT32_MAX;
		}
		uint32_t needed = 0;
		for (uint32_t i = 0; i < h->batches; i++)
			if (h->batch[i].tail) needed += count[i];
		if (needed > h->capacity - start) start = 0;
	}
	uint32_t at = start;
	for (uint32_t i = 0; i < h->batches; i++) {
		SavedBatch *b = &h->batch[i];
		if (start && count[i] && !b->tail) {
			first[i] = b->end - count[i];
		} else {
			first[i] = b->end = at;
			at += count[i];
		}
		b->tail = 0;
	}
	uint32_t copies = 0;
	for (uint32_t i = 0; i < *spans; i++) {
		CellSpan s = span[i];
		SavedBatch *b = &h->batch[s.batch];
		h->saved[i] = (SavedSpan){s.first, s.count, b->tail};
		b->tail = i + 1;
		if (first[s.batch] < start) continue;
		s.to = b->end;
		b->end += s.count;
		span[copies++] = s;
	}
	*spans = copies;
	h->used = at;
	return (MeshRange){start, at - start};
}

void cityCellsCopySpans(const CellSpan *span, uint32_t spans, const uint16_t *indices, uint16_t *out)
{
	for (uint32_t s = 0; s < spans; s++)
		memcpy(out + span[s].to, indices + span[s].first, span[s].count * sizeof *out);
}

void cityCellsCopy(const CityCells *cells, const uint16_t *indices, uint16_t *out)
{
	cityCellsCopySpans(cells->span, cells->spans, indices, out);
}
