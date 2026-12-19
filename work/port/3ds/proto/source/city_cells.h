#ifndef MSR_CITY_CELLS_H
#define MSR_CITY_CELLS_H
/* The city's box tree as cells (city_cells_format.h; queue P3): the checks of a loaded sidecar, the walk of the tree
 * against the view and the gathering of the visible triangles' indices, material by material. Portable C.
 *
 * A view is selected and planned in ordinary memory (the renderer's worker job, render_worker.h); only the copy writes
 * the index buffer the GPU reads, on the main thread.
 *
 * Nothing here changes a picture: a node is left out only when its box lies wholly outside the view; with the back
 * faces culled by the GPU (queue P4), a run of triangles is left out only when the eye is behind every one of them; and
 * the gathered triangles of a material keep the order they have in the mesh. */
#include "city_cells_format.h"
#include "mesh_index.h"
#include <stdbool.h>

enum { CITY_CELL_PLANES = 5 };

/* A run: consecutive triangles of one range whose normals share their largest axis and its sign (design section 4.2).
 * normal[axis][low/high]: bounds of the unit normals times 127, rounded outward. dmin: minimum normal . (first corner - node
 * centre). All are back faces when the largest normal . (eye - node centre) the bounds allow stays below dmin.
 * thin: one over the smallest height of the run's triangles. A back face seen almost edge-on can turn into a front
 * face when its screen corners are rounded to the sixteenth of a pixel the GPU rasterises on, and then covers a
 * pixel; so a run is only left out when every triangle is at least CELL_THIN_PIXELS wide on screen, seen from behind.
 * The rounding moves a corner by 0.044 pixels at most, which cannot turn over a triangle wider than 0.13. */
#define CELL_THIN_PIXELS 0.15f
typedef struct {
	uint16_t tris;
	int8_t normal[3][2];
	float dmin, thin;
	/* Tight bounds of these corners, including two-sided and degenerate triangles.
	 * Built on load, independent of the sidecar format. */
	float box[3][2];                 /* box[axis][0] = minimum, box[axis][1] = maximum */
} CellRun;

/* The viewer of the back-face skip: the camera, the scale of its position for the margin (positionScale) and its focal
 * length in pixels, the smaller of the two screen axes. */
typedef struct {
	float eye[3], scale, focal;
	const float (*plane)[4];       /* optional CITY_CELL_PLANES inward clip planes */
	uint32_t *outsideCorners;      /* optional counter local to the calling view */
} CellViewer;

/* Corners first .. first + count of one material, to be copied to position to of the view's index list. */
typedef struct { uint32_t first, count, to; uint16_t batch; } CellSpan;

typedef struct {
	void *file;                    /* the sidecar, owned */
	const CellNode *node;
	const CellRange *range;
	const uint8_t *vramRank;       /* one per material batch (queue P7) */
	uint32_t nodes, ranges, batches;
	CellRun *run;                  /* NULL: no back-face skip (cityCellsBuildRuns) */
	uint32_t *runFirst;            /* ranges + 1 entries */
	uint32_t runs;
	CellSpan *span;                /* the planned view */
	uint32_t spans, spanCapacity;
} CityCells;

/* Takes over file (from malloc), also when it refuses it. batch: the material table's corner ranges; the cell ranges
 * must cover each of them exactly once, in corner order. NULL on success, else the reason; *cells is then empty. */
const char *cityCellsParse(CityCells *cells, void *file, size_t size, uint32_t corners, uint32_t meshFnv,
                           uint32_t materialsCrc, const MeshRange *batch, uint32_t batches);
void cityCellsFree(CityCells *cells);

/* The numbers of the nodes in view that have ranges, in node order, into out (cells->nodes entries). plane: x, y, z, w
 * with unit normals pointing into the view; a box is out when it lies wholly behind one by more than the margin of
 * drawBoundsOutside (render_bounds.c). The top nodes of the city tree are never tested: their boxes need not hold
 * their descendants (the original gives them only its visibility test). */
uint32_t cityCellsSelect(const CityCells *cells, const float plane[CITY_CELL_PLANES][4], float eyeScale, uint16_t *out);
/* The original's cut on top of the view test (queue P6, city_select.h): a city node is out when hidden[its number] is
 * set (NULL: none is), and any node when it lies further from eye than far x its class factor, plus its half size, on
 * some axis (far 0: no distance cut). factor: 6 per-class factors (NULL = main-view table 0x8c11477c; mirror uses
 * 0x8c114794). The first level of the city tree has the hidden bit only. cut NULL: neither. */
typedef struct { float eye[3], far; const uint8_t *hidden; const float *factor; } CellCut;
uint32_t cityCellsSelectCut(const CityCells *cells, const float plane[CITY_CELL_PLANES][4], float eyeScale,
                            const CellCut *cut, uint16_t *out);

/* Splits every range of the batches with skip[b] == 0 into runs. position gives a corner of the mesh. False (no
 * memory, or the file was not accepted): the gather then keeps every triangle of the ranges. */
bool cityCellsBuildRuns(CityCells *cells, const uint8_t *skip,
                        void (*position)(const void *user, uint32_t corner, float out[3]), const void *user);
/* Marks every run of batches with twoSided[b] != 0 so cityCellsPlan never drops their back faces. */
void cityCellsKeepBothSides(CityCells *cells, const uint8_t *twoSided);

/* Plans the index list of the selected nodes' ranges: all of batch 0 first, then batch 1 and so on; a batch's
 * triangles stay in corner order. skip[b] != 0 leaves batch b out (the blended materials, which have their own sorted
 * pass). first[b] and count[b] (cells->batches entries each) say where batch b goes. False, with nothing planned, when
 * the list would be longer than capacity indices.
 * viewer: leave out the runs that face away from it, by more than the margin of drawBoundsOutside and clearly enough
 * on screen (CellRun), and add their corners to *backCorners; NULL keeps both sides. */
bool cityCellsPlan(CityCells *cells, const uint16_t *selected, uint32_t selectedCount, const uint8_t *skip,
                   const CellViewer *viewer, uint32_t capacity, uint32_t *first, uint32_t *count,
                   uint32_t *backCorners);
/* Thread-safe form of cityCellsPlan / cityCellsCopy using caller-owned span scratch (never mutates *cells),
 * used by the rear mirror while core 2 runs renderCityPrepare on the main view. Supply at least
 * cells->spanCapacity entries and select each node at most once as in cityCellsSelect. */
bool cityCellsPlanInto(const CityCells *cells, const uint16_t *selected, uint32_t selectedCount, const uint8_t *skip,
                       const CellViewer *viewer, uint32_t capacity, CellSpan *spanOut, uint32_t *spansOut,
                       uint32_t *first, uint32_t *count, uint32_t *backCorners);
/* Optional history for one caller's index buffer. Uses ordinary heap memory, free with free().
 * After a successful Plan[Into], retain the unchanged materials in place. Rewrites first[] for
 * drawing, and compacts span[] to JUST the copies needed by cityCellsCopySpans. Its return
 * value is the one consecutive range written, in indices. Null history keeps the full copy.
 * Discard the history if the last plan never reached the buffer (e.g. a skipped frame). */
typedef struct CellHistory CellHistory;
CellHistory *cityCellsHistory(uint32_t batches, uint32_t capacity);
void cityCellsDiscard(CellHistory *history);
MeshRange cityCellsReuse(CellHistory *history, CellSpan *span, uint32_t *spans,
                         uint32_t *first, const uint32_t *count, uint32_t total);

/* Writes the planned list into out. indices: the city's, one per corner. */
void cityCellsCopy(const CityCells *cells, const uint16_t *indices, uint16_t *out);
void cityCellsCopySpans(const CellSpan *span, uint32_t spans, const uint16_t *indices, uint16_t *out);

#endif
