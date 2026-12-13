/* city_cells_format.h: the two city sidecars written by tools/add_city_cells.py (queue P3, P6, P7;
 * qa/integration/tracks/T1-design-P2-P7.md sections 4.1 and 10; the tree and visibility facts are E13).
 * The meshes are not changed: a cell range names corners of the circuit's existing city .msh.
 * All values are little-endian. The manifest keys are city_cells= and city_pvs=; without them the city is drawn
 * as before.
 *
 * city_cells.bin, no padding between the parts:
 *   CellsHeader
 *   CellNode  node[nodes]
 *   CellRange range[ranges]
 *   uint8_t   vramRank[batches]
 * file size = 36 + 36 * nodes + 8 * ranges + batches.
 *
 * Nodes. node[0 .. cityNodes) are every node of the area's box tree, empty ones too, in the original's pre-order:
 * node i is bit number i of a visibility stream (until hidden nodes skip their children). Then every node of the
 * route's barrier models, then every node of the route's mesh. subtree = number of descendants, so the next
 * sibling of node i is i + 1 + node[i].subtree; the first top node is 0 and each kind starts with a top node.
 *   c, h    box centre and half size, the file's values (E13: the original's own differ by rounding, except
 *           that it never draws an empty leaf)
 *   klass   index into the class factor table {1, 1.5, 3.5, 0.35, 10, 1.5} (E13 section 2). City: the class of
 *           the node's top node. Barrier (E13b): 2 on a barrier's top node, whose own ranges are its sign
 *           boards (x3.5), 0 on its child meshes (x1.0). Route mesh: 0 (plain far). Each barrier and route
 *           node is tested with its own klass; a city top node gets the visibility bit only, no distance or
 *           screen test. A barrier's top box covers its signs and its children, so signs are drawn at least as
 *           often as by the original, which tests them on the box of the sign vertices alone
 *   kind    CITY_CELL_*; only CITY_CELL_CITY nodes have a visibility bit
 *
 * Ranges. The ranges of node i are range[firstRange .. firstRange + rangeCount), in ascending batch order, and
 * firstRange of node i + 1 is firstRange + rangeCount of node i. A range is 3 * tris consecutive corners starting
 * at firstCorner, all inside material batch `batch` (row of city_materials.txt). The ranges cover every corner of
 * the mesh exactly once. Inside one batch the corners are in node order.
 * Draw the ranges of every selected node, not only of leaves: in the city and route trees only leaves have ranges,
 * but barrier models also carry triangles on nodes that have children.
 *
 * vramRank[b]: 0 = the best use of VRAM (pixels won per texture byte along the route), larger = worse up to 254,
 * equal for batches that share a texture; 255 = never won a pixel. With more than 255 textures seen, positions are
 * scaled to 0..254, so neighbours in the order share a rank.
 *
 * city_pvs.bin:
 *   CityPvsHeader, then `bytes` bytes: the P file's visibility block verbatim, which is a uint32 unit size in bytes
 *   (8, 12, 16 or 20) followed by the streams. The stream of visibility id v starts at block + 4 + v * unit.
 *   One bit per city node in pre-order, LSB first; 1 = hidden, and a hidden node's descendants use no bits.
 *   The id is the fourth uint16 of the road triangle under the camera in selected_collision.bin.
 */
#ifndef MSR_CITY_CELLS_FORMAT_H
#define MSR_CITY_CELLS_FORMAT_H
#include <stddef.h>
#include <stdint.h>

#define CITY_CELLS_MAGIC "MSCC"
#define CITY_CELLS_VERSION 1u
#define CITY_PVS_MAGIC "MSPV"
#define CITY_PVS_VERSION 1u
#define CITY_VRAM_RANK_UNSEEN 255u

enum { CITY_CELL_CITY = 0, CITY_CELL_BARRIER = 1, CITY_CELL_ROUTE = 2 };

typedef struct {
	char magic[4];          /* CITY_CELLS_MAGIC, not terminated */
	uint16_t version;       /* CITY_CELLS_VERSION */
	uint16_t headerBytes;   /* sizeof(CellsHeader) */
	uint32_t corners;       /* of the city mesh */
	uint32_t batches;       /* rows of city_materials.txt */
	uint32_t meshFnv;       /* FNV-1a 32 of the whole city .msh (asset_hash.h) */
	uint32_t materialsCrc;  /* CRC-32 of city_materials.txt, as in the MTX1 texture archive */
	uint32_t nodes;
	uint32_t cityNodes;
	uint32_t ranges;
} CellsHeader;

typedef struct {
	float c[3], h[3];
	uint32_t firstRange;
	uint16_t rangeCount;
	uint16_t subtree;
	uint8_t klass;
	uint8_t kind;
	uint16_t pad;           /* 0 */
} CellNode;

typedef struct {
	uint32_t firstCorner;
	uint16_t tris;
	uint16_t batch;
} CellRange;

typedef struct {
	char magic[4];          /* CITY_PVS_MAGIC, not terminated */
	uint32_t version;       /* CITY_PVS_VERSION */
	uint32_t bytes;         /* size of the block that follows */
} CityPvsHeader;

_Static_assert(sizeof(CellsHeader) == 36, "CellsHeader is 36 bytes on disk");
_Static_assert(offsetof(CellsHeader, corners) == 8 && offsetof(CellsHeader, ranges) == 32, "CellsHeader layout");
_Static_assert(sizeof(CellNode) == 36, "CellNode is 36 bytes on disk");
_Static_assert(offsetof(CellNode, firstRange) == 24 && offsetof(CellNode, subtree) == 30 &&
               offsetof(CellNode, klass) == 32 && offsetof(CellNode, kind) == 33, "CellNode layout");
_Static_assert(sizeof(CellRange) == 8, "CellRange is 8 bytes on disk");
_Static_assert(offsetof(CellRange, tris) == 4 && offsetof(CellRange, batch) == 6, "CellRange layout");
_Static_assert(sizeof(CityPvsHeader) == 12, "CityPvsHeader is 12 bytes on disk");
#endif
