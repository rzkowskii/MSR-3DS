#ifndef MSR_RENDER_ASSETS_H
#define MSR_RENDER_ASSETS_H
/* Loading of the pack's meshes (MSHM), textures (TEXF) and material tables into linear memory, and the vertex buffer
 * descriptions made from them. Owns no state. */
#include <3ds.h>
#include <citro3d.h>
#include <stdbool.h>
#include <stdint.h>
#include "render_load.h"
#include "mesh_index.h"

typedef struct { float x, y, z; } fpos;
typedef struct { s16 u, v; }    fuv;
typedef struct { u8 r, g, b, a; } fcol;

typedef struct {
	fpos *pos;      /* linearAlloc, one entry per triangle corner (de-indexed) */
	fuv  *uv;
	fcol *col;
	u32   vcount;   /* number of triangle corners */
} CpuMesh;

typedef enum {
	MESH_LOAD_OK, MESH_LOAD_MISSING, MESH_LOAD_INVALID, MESH_LOAD_IO, MESH_LOAD_MEMORY, MESH_LOAD_CANCELLED
} MeshLoadResult;

void freeMesh(CpuMesh *mesh);
/* Replaces *out only on success. sourceHash (may be NULL) receives the FNV of the file. */
MeshLoadResult loadMesh(const char *path, CpuMesh *out, uint32_t *sourceHash, RaceLoadControl *load);

/* The city as the GPU draws it (queue P2): one interleaved 20-byte vertex for the equal corners of a material, drawn
 * through 16-bit indices. Corner i of the pack's stream is idx[i], so material ranges stay corner ranges. */
typedef struct { float x, y, z; s16 u, v; u8 r, g, b, a; } CityVtx;
typedef struct {
	CityVtx *vtx;                 /* linear */
	u16 *idx;                     /* linear, one per corner, local to its page */
	MeshPages pages;              /* corners 0: nothing loaded */
	u32 pageFirst[MESH_PAGES];    /* each page's first vertex in vtx, on a 128-byte boundary */
	C3D_BufInfo page[MESH_PAGES];
} IndexedMesh;

/* Turns a loaded corner mesh into *out and frees it (also on failure). ranges: the material ranges, or NULL. */
bool indexCityMesh(IndexedMesh *out, CpuMesh *source, const MeshRange *ranges, u32 rangeCount);
void freeIndexedMesh(IndexedMesh *mesh);
/* A car body or attachment: position and uv interleaved, shared by every car that draws the mesh; the colour in its
 * own stream, because it is relit per car and frame. One vertex page, so at most 65,536 distinct vertices. */
typedef struct { fpos pos; fuv uv; } CarVtx;
typedef struct {
	CarVtx *vtx;       /* linear */
	fcol *col;         /* linear: the mesh's own colours (the player's) */
	u16 *idx;          /* linear, one per corner */
	u16 *light;        /* heap: lighting-table index of each vertex; NULL when the mesh is never relit */
	u32 corners, vertices;
	C3D_BufInfo bufs;  /* vtx and col */
} CarMesh;

/* Turns a loaded corner mesh into *out and frees it. light: one lighting-table index per corner from malloc, or NULL;
 * corners with different indices stay different vertices. Both are consumed, also on failure. ranges: corners of
 * different ranges are never merged (NULL: one range). */
bool indexCarMesh(CarMesh *out, CpuMesh *source, u16 *light, const MeshRange *ranges, u32 rangeCount);
/* Whether indexCarMesh, loadMesh or a texture load ran out of memory since the last reset. */
void renderAssetsMemoryReset(void);
bool renderAssetsMemoryFailed(void);
/* The vertex buffers of mesh with the colour stream col, mesh->vertices entries (an opponent's). */
bool describeCarBufs(C3D_BufInfo *bi, const CarMesh *mesh, const fcol *col);
void freeCarMesh(CarMesh *mesh);

/* The corner ranges of a material table, without its textures. False unless they cover exactly corners.
 * crc (may be NULL) receives the CRC-32 of the whole table, as city_cells.bin and the texture archive hold it. */
bool readMaterialRanges(const char *table, u32 corners, MeshRange *ranges, u32 capacity, u32 *count, uint32_t *crc);

/* One TEXF file. *cacheRangesReady is cleared when its cache write-back fails; it is never set here. */
bool loadTexf(const char *path, C3D_Tex *tex, bool *cacheRangesReady, RaceLoadControl *load);
/* loadTexf that also requires the CRC of the header to be expectedCrc (hex; NULL or empty: any). */
bool loadBoundTexf(const char *path, C3D_Tex *tex, bool *cacheRangesReady, RaceLoadControl *load,
                   const char *expectedCrc);

/* One material row: a range of triangle corners, how it blends, whether it is two-sided, and its texture. */
typedef struct {
	u32 first, count;
	u8 mode;
	bool explicitMode;
	bool twoSided;
	bool explicitTwoSided;
	C3D_Tex ownedTexture;
	C3D_Tex *texture;  /* This batch's texture or an earlier batch's owner. */
} CityBatch;

void freeMaterials(CityBatch *batches, u32 *count);
/* Reads a material table and its textures, from the MTX1 archive when archivePath is given. */
bool loadMaterials(const char *assetRoot, const char *table, const char *archivePath, u32 corners,
                   CityBatch *batches, u32 capacity, u32 *batchCount, bool shareLoose, bool allowMipmaps,
                   RaceLoadView *view, RaceLoadStage stage, RaceLoadControl *load,
                   const uint32_t *expectedMaterialsCrc);

/* Position, uv and colour arrays as the shader's three buffers. */
bool describeBufInfo(C3D_BufInfo *bi, const fpos *pos, const fuv *uv, const fcol *col);
/* describeBufInfo and the cache write-back of the three arrays. */
bool setupBufInfo(C3D_BufInfo *bi, const fpos *pos, const fuv *uv, const fcol *col, u32 count);

#endif
