/* render_assets.c: see render_assets.h. */
#ifdef __3DS__
#include "render_assets.h"
#include "asset_config.h"
#include "asset_hash.h"
#include "asset_packet_read.h"
#include "diag.h"
#include "packstamp.h"
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ meshes */

/* Little-endian MSHM. Position and RGBA occupy 16 bytes before optional UV. */
typedef struct {
	char     magic[4];   /* "MSHM" */
	u16      version;    /* 1 indexed, 2 sequential triangle corners */
	u16      flags;      /* bit0 has_uv, bit1 has_color, bit2 pos is s13.18 */
	u32      vcount;
	u32      icount;     /* v1: 3 indices per face, v2: zero */
	u32      stride;     /* 16 without uv, 20 with */
	u32      primitive;  /* 0 = triangle list */
	char     magic2[4];  /* "MSH1" */
	u32      reserved;
} MshHdr;

_Static_assert(sizeof(MshHdr) == 32, "MSHM header size");
_Static_assert(sizeof(fuv) == 2 * sizeof(s16), "MSHM UV record size");

/* Set by the mesh and texture loads when an allocation failed, so that a caller can say so instead of blaming the
 * pack. */
static bool outOfMemory;

void freeMesh(CpuMesh *mesh)
{
	if (mesh->pos) linearFree(mesh->pos);
	if (mesh->uv) linearFree(mesh->uv);
	if (mesh->col) linearFree(mesh->col);
	memset(mesh, 0, sizeof *mesh);
}

typedef struct {
	u64 ticks;
	size_t bytes;
	unsigned reads;
} MeshReadStats;

static bool readMeshBytes(FILE *file, void *out, size_t bytes, MeshReadStats *io)
{
	const u64 start = svcGetSystemTick();
	size_t read = fread(out, 1, bytes, file);
	io->ticks += svcGetSystemTick() - start;
	io->bytes += read;
	io->reads++;
	return read == bytes;
}

MeshLoadResult loadMesh(const char *path, CpuMesh *out, uint32_t *sourceHash, RaceLoadControl *load)
{
	const u64 start = svcGetSystemTick();
	FILE *f = NULL;
	MshHdr h = {0};
	CpuMesh mesh = {0};
	MeshReadStats io = {0};
	u8 *raw = NULL;
	u32 chunkCapacity = 0;
	MeshLoadResult result = MESH_LOAD_INVALID;
	uint32_t hash = ASSET_FNV32_INIT;
	if (!continueRaceLoad(load)) goto cancelled;
	const u64 openStart = svcGetSystemTick();
	AssetPacketStatus openResult = assetPacketOpen(path, &f);
	io.ticks += svcGetSystemTick() - openStart;
	if (openResult != ASSET_PACKET_READY) {
		result = openResult == ASSET_PACKET_MISSING ? MESH_LOAD_MISSING : MESH_LOAD_IO;
		goto done;
	}
	if (!readMeshBytes(f, &h, sizeof h, &io) ||
	    memcmp(h.magic, "MSHM", 4) || memcmp(h.magic2, "MSH1", 4) ||
	    (h.version != 1 && h.version != 2) || h.primitive != 0 || h.reserved != 0 ||
	    (h.flags & ~7u) || h.vcount < 3 || h.vcount > 600000u) goto done;
	const bool unindexed = h.version == 2;
	if (unindexed) {
		if (h.icount || h.vcount % 3) goto done;
	} else if (h.vcount > 65536u || h.icount < 3 || h.icount > 300000u || h.icount % 3) goto done;
	u32 corners = unindexed ? h.vcount : h.icount;

	const bool fixedPos = (h.flags & 4) != 0;
	const bool hasCol = (h.flags & 2) != 0;
	/* Early 16-byte files erroneously set the UV bit without storing UVs. */
	const bool legacy = h.flags == 5 && h.stride == 16;
	const bool hasUv = (h.flags & 1) != 0 && !legacy;
	if (h.stride != (hasUv ? 20u : 16u)) goto done;
	if (sourceHash) hash = assetFnv32(hash, &h, sizeof h);

	/* v1 keeps its indexed vertex table. v2 can halve the number of reads when
	 * a larger temporary batch fits, with the previous allocation as fallback. */
	enum { BASE_RECORDS = 3072, LARGE_RECORDS = 6144 };
	const size_t vertexBytes = unindexed ? 0 : (size_t)h.stride * h.vcount;
	const size_t recordBytes = unindexed ? h.stride : sizeof(u16);
	if (!continueRaceLoad(load)) goto cancelled;
	chunkCapacity = corners < BASE_RECORDS ? corners : BASE_RECORDS;
	if (vertexBytes) {
		raw = malloc(vertexBytes + chunkCapacity * recordBytes);
		if (!raw) goto noMemory;
	}
	for (size_t offset = 0; offset < vertexBytes;) {
		if (!continueRaceLoad(load)) goto cancelled;
		size_t bytes = vertexBytes - offset;
		if (bytes > BASE_RECORDS * h.stride) bytes = BASE_RECORDS * h.stride;
		if (!readMeshBytes(f, raw + offset, bytes, &io)) goto done;
		if (sourceHash) hash = assetFnv32(hash, raw + offset, bytes);
		offset += bytes;
	}
	if (!continueRaceLoad(load)) goto cancelled;
	mesh.pos = linearAlloc(corners * sizeof(fpos));
	mesh.uv  = linearAlloc(corners * sizeof(fuv));
	mesh.col = linearAlloc(corners * sizeof(fcol));
	if (!mesh.pos || !mesh.uv || !mesh.col) goto noMemory;
	if (unindexed) {
		/* Secure the required GPU buffers before trying optional larger scratch. */
		if (corners >= LARGE_RECORDS) {
			raw = malloc(LARGE_RECORDS * recordBytes);
			if (raw) chunkCapacity = LARGE_RECORDS;
		}
		if (!raw) raw = malloc(chunkCapacity * recordBytes);
		if (!raw) goto noMemory;
	}
	u8 *chunk = raw + vertexBytes;

	for (u32 first = 0; first < corners;) {
		if (!continueRaceLoad(load)) goto cancelled;
		u32 count = corners - first;
		if (count > chunkCapacity) count = chunkCapacity;
		if (!readMeshBytes(f, chunk, recordBytes * count, &io)) goto done;
		if (sourceHash) hash = assetFnv32(hash, chunk, recordBytes * count);
		for (u32 offset = 0; offset < count; offset++) {
			const u8 *v = chunk + recordBytes * offset;
			if (!unindexed) {
				u16 index;
				memcpy(&index, v, sizeof index);
				if (index >= h.vcount) goto done;
				v = raw + h.stride * index;
			}
			u32 i = first + offset;
			fpos position;
			if (fixedPos) {
				s32 q[3];
				memcpy(q, v, sizeof q);
				position = (fpos){q[0] / 262144.0f, q[1] / 262144.0f, q[2] / 262144.0f};
			} else {
				memcpy(&position, v, sizeof position);
				if (!isfinite(position.x) || !isfinite(position.y) || !isfinite(position.z))
					goto done;
			}
			mesh.pos[i] = position;
			fuv uv = {0};
			if (hasUv) {
				memcpy(&uv, v + 16, sizeof uv);
			}
			mesh.uv[i] = uv;
			mesh.col[i] = hasCol ? (fcol){v[12], v[13], v[14], v[15]}
			                    : (fcol){230, 102, 43, 255};
		}
		first += count;
	}
	if (!continueRaceLoad(load)) goto cancelled;
	const u64 eofStart = svcGetSystemTick();
	int extra = fgetc(f);
	io.ticks += svcGetSystemTick() - eofStart;
	if (extra != EOF) goto done;
	mesh.vcount = corners;
	result = MESH_LOAD_OK;
	goto done;

noMemory:
	outOfMemory = true;
	result = MESH_LOAD_MEMORY;
	goto done;
cancelled:
	result = MESH_LOAD_CANCELLED;
done:
	free(raw);
	if (f) {
		bool readFailed = ferror(f);
		const u64 closeStart = svcGetSystemTick();
		if (fclose(f) != 0 || readFailed) result = MESH_LOAD_IO;
		io.ticks += svcGetSystemTick() - closeStart;
	}
	if (load->cancelled || (result == MESH_LOAD_OK && !continueRaceLoad(load))) result = MESH_LOAD_CANCELLED;
	if (result == MESH_LOAD_OK) {
		freeMesh(out);
		*out = mesh;
		if (sourceHash) *sourceHash = hash;
	} else freeMesh(&mesh);
	static const char *const names[] = {"ok", "missing", "invalid", "io-error", "no-memory", "cancelled"};
	const double scale = 1000.0/SYSCLOCK_ARM11;
	diagLog("MESH LOAD path=%.240s result=%s version=%u corners=%lu batch=%lu reads=%u bytes=%zu io_ms=%.1f total_ms=%.1f",
	        path,names[result],(unsigned)h.version,(unsigned long)mesh.vcount,(unsigned long)chunkCapacity,
	        io.reads,io.bytes,io.ticks*scale,(svcGetSystemTick()-start)*scale);
	return result;
}

/* ------------------------------------------------------------------ indexed meshes */

_Static_assert(sizeof(CityVtx) == 20, "city vertex is position, uv, colour with no padding");

void freeIndexedMesh(IndexedMesh *mesh)
{
	if (mesh->vtx) linearFree(mesh->vtx);
	if (mesh->idx) linearFree(mesh->idx);
	memset(mesh, 0, sizeof *mesh);
}

bool indexCityMesh(IndexedMesh *out, CpuMesh *source, const MeshRange *ranges, u32 rangeCount)
{
	enum { PAGE_ALIGN = 32 };     /* 32 vertices are 640 bytes, a multiple of 128 */
	const u64 start = svcGetSystemTick();
	const u32 corners = source->vcount;
	IndexedMesh mesh = {0};
	mesh.idx = linearAlloc(corners * sizeof *mesh.idx);
	bool ok = mesh.idx && meshIndexBuild(&source->pos[0].x, &source->uv[0].u, &source->col[0].r, NULL, corners,
	                                     ranges, rangeCount, MESH_PAGES, mesh.idx, &mesh.pages);
	u32 total = 0;
	for (u32 p = 0; ok && p < mesh.pages.pages; p++) {
		mesh.pageFirst[p] = total;
		total += mesh.pages.pageVertex[p + 1] - mesh.pages.pageVertex[p];
		total = (total + PAGE_ALIGN - 1) / PAGE_ALIGN * PAGE_ALIGN;
	}
	if (ok) {
		mesh.vtx = linearAlloc(total * sizeof *mesh.vtx);
		ok = mesh.vtx != NULL;
	}
	if (ok) memset(mesh.vtx, 0, total * sizeof *mesh.vtx);
	for (u32 p = 0; ok && p < mesh.pages.pages; p++) {
		CityVtx *to = mesh.vtx + mesh.pageFirst[p];
		for (u32 i = mesh.pages.pageVertex[p]; i < mesh.pages.pageVertex[p + 1]; i++, to++) {
			const fpos at = source->pos[i];
			const fuv uv = source->uv[i];
			const fcol col = source->col[i];
			*to = (CityVtx){ at.x, at.y, at.z, uv.u, uv.v, col.r, col.g, col.b, col.a };
		}
		BufInfo_Init(&mesh.page[p]);
		ok = BufInfo_Add(&mesh.page[p], mesh.vtx + mesh.pageFirst[p], sizeof *mesh.vtx, 3, 0x210) >= 0;
	}
	ok = ok && R_SUCCEEDED(GSPGPU_FlushDataCache(mesh.vtx, total * sizeof *mesh.vtx)) &&
	     R_SUCCEEDED(GSPGPU_FlushDataCache(mesh.idx, corners * sizeof *mesh.idx));
	freeMesh(source);
	diagLog("MESH INDEX corners=%lu vertices=%lu pages=%lu ranges=%lu ms=%.1f result=%s", (unsigned long)corners,
	        (unsigned long)mesh.pages.vertices, (unsigned long)mesh.pages.pages, (unsigned long)(ranges ? rangeCount : 1),
	        (svcGetSystemTick() - start) * (1000.0 / SYSCLOCK_ARM11), ok ? "ok" : "error");
	freeIndexedMesh(out);
	if (ok) *out = mesh;
	else freeIndexedMesh(&mesh);
	return ok;
}

_Static_assert(sizeof(CarVtx) == 16, "car vertex is position and uv with no padding");

void freeCarMesh(CarMesh *mesh)
{
	if (mesh->vtx) linearFree(mesh->vtx);
	if (mesh->col) linearFree(mesh->col);
	if (mesh->idx) linearFree(mesh->idx);
	free(mesh->light);
	memset(mesh, 0, sizeof *mesh);
}

bool describeCarBufs(C3D_BufInfo *bi, const CarMesh *mesh, const fcol *col)
{
	BufInfo_Init(bi);
	return BufInfo_Add(bi, mesh->vtx, sizeof *mesh->vtx, 2, 0x10) >= 0 &&
	       BufInfo_Add(bi, col, sizeof *col, 1, 0x2) >= 0;
}

void renderAssetsMemoryReset(void) { outOfMemory = false; }
bool renderAssetsMemoryFailed(void) { return outOfMemory; }

bool indexCarMesh(CarMesh *out, CpuMesh *source, u16 *light, const MeshRange *ranges, u32 rangeCount)
{
	const u32 corners = source->vcount;
	CarMesh mesh = { .light = light, .corners = corners };
	MeshPages pages;
	mesh.idx = linearAlloc(corners * sizeof *mesh.idx);
	bool ok = mesh.idx && meshIndexBuild(&source->pos[0].x, &source->uv[0].u, &source->col[0].r, light, corners,
	                                     ranges, rangeCount, 1, mesh.idx, &pages);
	if (ok) {
		mesh.vertices = pages.vertices;
		mesh.vtx = linearAlloc(mesh.vertices * sizeof *mesh.vtx);
		mesh.col = linearAlloc(mesh.vertices * sizeof *mesh.col);
		ok = mesh.vtx && mesh.col;
		if (!ok) outOfMemory = true;
	}
	if (!mesh.idx) outOfMemory = true;
	if (ok) {
		for (u32 i = 0; i < mesh.vertices; i++) mesh.vtx[i] = (CarVtx){ source->pos[i], source->uv[i] };
		memcpy(mesh.col, source->col, mesh.vertices * sizeof *mesh.col);
		ok = describeCarBufs(&mesh.bufs, &mesh, mesh.col) &&
		     R_SUCCEEDED(GSPGPU_FlushDataCache(mesh.vtx, mesh.vertices * sizeof *mesh.vtx)) &&
		     R_SUCCEEDED(GSPGPU_FlushDataCache(mesh.col, mesh.vertices * sizeof *mesh.col)) &&
		     R_SUCCEEDED(GSPGPU_FlushDataCache(mesh.idx, corners * sizeof *mesh.idx));
	}
	freeMesh(source);
	diagLog("MESH INDEX car corners=%lu vertices=%lu result=%s", (unsigned long)corners, (unsigned long)mesh.vertices,
	        ok ? "ok" : "error");
	freeCarMesh(out);
	if (ok) *out = mesh;
	else freeCarMesh(&mesh);
	return ok;
}

bool readMaterialRanges(const char *table, u32 corners, MeshRange *ranges, u32 capacity, u32 *count, uint32_t *crc)
{
	*count = 0;
	uint32_t sum = 0;
	FILE *f = fopen(table, "rb");
	if (!f) return false;
	char line[256];
	u32 next = 0, first, size;
	bool ok = fgets(line, sizeof line, f) &&
	          (!strcmp(line, "MSRM1\n") || !strcmp(line, "MSRM2\n") || !strcmp(line, "MSRM3\n"));
	if (ok) sum = packCrc32(sum, line, strlen(line));
	while (ok && fgets(line, sizeof line, f)) {
		sum = packCrc32(sum, line, strlen(line));
		ok = *count < capacity && sscanf(line, "%"SCNu32" %"SCNu32, &first, &size) == 2 &&
		     first == next && size && !(size % 3) && size <= corners - next;
		if (ok) {
			ranges[(*count)++] = (MeshRange){ first, size };
			next += size;
		}
	}
	ok = ok && !ferror(f) && next == corners;
	if (crc) *crc = sum;
	return fclose(f) == 0 && ok;
}

/* ------------------------------------------------------------------ TEXF texture */

typedef struct {
	char magic[4];   /* "TEXF" */
	u16  version, picafmt, w, h, bpp, tiling;
	u32  length, crc;
} TexfHdr;

typedef struct {
	u64 ioTicks, allocTicks, crcTicks;
	u64 openTicks, closeTicks;
	u32 openAttempts;
	size_t payloadBytes;
} TextureLoadTiming;

_Static_assert(sizeof(TexfHdr) == 24, "TEXF header size");

static bool validTextureSide(u16 side)
{
	return side >= 8 && side <= 1024 && (side & (side - 1)) == 0;
}

static bool loadTexfRecord(FILE *f, C3D_Tex *tex, bool single, bool allowMipmaps,
                           TextureLoadTiming *timing, RaceLoadControl *load, uint32_t *headerCrc)
{
	if (!continueRaceLoad(load)) return false;
	TexfHdr h;
	u64 started = svcGetSystemTick();
	bool headerRead = fread(&h, sizeof h, 1, f) == 1;
	timing->ioTicks += svcGetSystemTick() - started;
	const bool fmtOk = ((h.picafmt == 2 || h.picafmt == 3 || h.picafmt == 4) && h.bpp == 2) ||
	                   (h.picafmt == 12 && h.bpp == 0) ||
	                   (h.picafmt == 13 && h.bpp == 1);
	if (!headerRead || memcmp(h.magic, "TEXF", 4) ||
	    !fmtOk || h.tiling != 1 ||
	    !validTextureSide(h.w) || !validTextureSide(h.h)) return false;
	/* City TEXF v2 stores the base image followed by all levels through 8x8. */
	const bool mipmapped = h.version == 2;
	if (mipmapped ? !allowMipmaps || h.w != h.h || h.w < 16 : h.version != 1) return false;
	const u32 baseBytes = h.picafmt == 12 ? (u32)h.w * h.h / 2 : (u32)h.w * h.h * h.bpp;
	const u32 expectedBytes = mipmapped
	    ? C3D_TexCalcTotalSize(baseBytes, C3D_TexCalcMaxLevel(h.w, h.h)) : baseBytes;
	if (h.length != expectedBytes) return false;
	if (!continueRaceLoad(load)) return false;
	/* TEXF assigns different numbers to the two RGBA formats; 12/13 match GPU_ETC1/GPU_ETC1A4. */
	GPU_TEXCOLOR format = h.picafmt == 4 ? GPU_RGBA5551 :
	                      h.picafmt == 2 ? GPU_RGBA4 :
	                      h.picafmt == 12 ? GPU_ETC1 :
	                      h.picafmt == 13 ? GPU_ETC1A4 : GPU_RGB565;
	started = svcGetSystemTick();
	bool allocated = mipmapped ? C3D_TexInitMipmap(tex, h.w, h.h, format)
	                           : C3D_TexInit(tex, h.w, h.h, format);
	timing->allocTicks += svcGetSystemTick() - started;
	if (!allocated) {
		outOfMemory = true;
		return false;
	}
	u32 bytes;
	u8 *pixels = C3D_Tex2DGetImagePtr(tex, -1, &bytes);
	bool ok = pixels && bytes == h.length;
	uint32_t crc = 0;
	const size_t maxRead = 64u * 1024u;
	for (size_t offset = 0; ok && offset < bytes;) {
		if (!continueRaceLoad(load)) { ok = false; break; }
		size_t count = bytes - offset;
		if (count > maxRead) count = maxRead;
		started = svcGetSystemTick();
		size_t copied = fread(pixels + offset, 1, count, f);
		timing->ioTicks += svcGetSystemTick() - started;
		timing->payloadBytes += copied;
		if (copied != count || ferror(f)) { ok = false; break; }
		started = svcGetSystemTick();
		crc = packCrc32(crc, pixels + offset, count);
		timing->crcTicks += svcGetSystemTick() - started;
		offset += count;
	}
	if (ok && single) {
		ok = continueRaceLoad(load);
		if (ok) {
			started = svcGetSystemTick();
			ok = fgetc(f) == EOF && !ferror(f);
			timing->ioTicks += svcGetSystemTick() - started;
		}
	}
	ok = ok && crc == h.crc && continueRaceLoad(load);
	if (!ok) { C3D_TexDelete(tex); return false; }
	if (headerCrc) *headerCrc=packCrc32(0,&h,sizeof h);
	C3D_TexSetFilter(tex, GPU_LINEAR, GPU_LINEAR);
	if (mipmapped) C3D_TexSetFilterMipmap(tex, GPU_NEAREST);
	C3D_TexSetWrap(tex, GPU_REPEAT, GPU_REPEAT);
	return true;
}

static bool readTexfFile(const char *path, C3D_Tex *tex, bool allowMipmaps,
                         TextureLoadTiming *timing, RaceLoadControl *load, uint32_t *headerCrc)
{
	if (!pollRaceLoad(load)) return false;
	u64 started = svcGetSystemTick();
	FILE *f = fopen(path, "rb");
	u64 elapsed = svcGetSystemTick() - started;
	timing->openAttempts++;
	timing->openTicks += elapsed;
	timing->ioTicks += elapsed;
	if (!f) return false;
	bool ok = loadTexfRecord(f, tex, true, allowMipmaps, timing, load, headerCrc);
	started = svcGetSystemTick();
	int closeResult = fclose(f);
	elapsed = svcGetSystemTick() - started;
	timing->closeTicks += elapsed;
	timing->ioTicks += elapsed;
	if (ok && (closeResult != 0 || !pollRaceLoad(load))) { C3D_TexDelete(tex); return false; }
	return ok;
}

bool loadBoundTexf(const char *path, C3D_Tex *tex, bool *cacheRangesReady, RaceLoadControl *load,
                          const char *expectedCrc)
{
	TextureLoadTiming timing = {0};
	uint32_t headerCrc;
	bool bound = expectedCrc && expectedCrc[0];
	if (!readTexfFile(path, tex, false, &timing, load, bound ? &headerCrc : NULL)) return false;
	if (bound && headerCrc != (uint32_t)strtoul(expectedCrc, NULL, 16)) {
		diagLog("SCENE sky identity mismatch path=%s expected=%s actual=%08lx",
		        path, expectedCrc, (unsigned long)headerCrc);
		C3D_TexDelete(tex);
		return false;
	}
	if (!pollRaceLoad(load)) { C3D_TexDelete(tex); return false; }
	u32 bytes;
	const void *pixels = C3D_Tex2DGetImagePtr(tex, 0, &bytes);
	if (R_FAILED(GSPGPU_FlushDataCache(pixels, bytes))) *cacheRangesReady = false;
	if (!pollRaceLoad(load)) { C3D_TexDelete(tex); return false; }
	return true;
}

bool loadTexf(const char *path, C3D_Tex *tex, bool *cacheRangesReady, RaceLoadControl *load)
{
	return loadBoundTexf(path, tex, cacheRangesReady, load, NULL);
}

/* ------------------------------------------------------------------ materials */

static bool ownsMaterialTexture(const CityBatch *batch)
{
	return batch->texture == &batch->ownedTexture;
}

void freeMaterials(CityBatch *batches, u32 *count)
{
	while (*count) {
		CityBatch *batch = &batches[--*count];
		if (ownsMaterialTexture(batch)) C3D_TexDelete(&batch->ownedTexture);
		batch->texture = NULL;
	}
}

static bool flushMaterialTextures(CityBatch *batches, u32 count, u32 *calls, RaceLoadControl *load)
{
	/* Merge only adjacent 2D texture allocations, including every mip level. */
	for (u32 first = 0; first < count;) {
		if (!pollRaceLoad(load)) return false;
		if (!ownsMaterialTexture(&batches[first])) { first++; continue; }
		u32 bytes;
		const void *start = C3D_Tex2DGetImagePtr(&batches[first].ownedTexture, -1, &bytes);
		uintptr_t address = (uintptr_t)start;
		u32 next = first + 1, images = 1;
		while (next < count) {
			if (!ownsMaterialTexture(&batches[next])) { next++; continue; }
			u32 imageBytes;
			uintptr_t image = (uintptr_t)C3D_Tex2DGetImagePtr(&batches[next].ownedTexture, -1, &imageBytes);
			if (image < address || image - address != bytes || imageBytes > UINT32_MAX - bytes) break;
			bytes += imageBytes;
			images++;
			next++;
		}
		(*calls)++;
		if (R_FAILED(GSPGPU_FlushDataCache(start, bytes))) {
			if (images == 1) return false;
			for (u32 i = first; i < next; i++) {
				if (!ownsMaterialTexture(&batches[i])) continue;
				if (!pollRaceLoad(load)) return false;
				u32 imageBytes;
				const void *image = C3D_Tex2DGetImagePtr(&batches[i].ownedTexture, -1, &imageBytes);
				(*calls)++;
				if (R_FAILED(GSPGPU_FlushDataCache(image, imageBytes))) return false;
			}
		}
		first = next;
	}
	return true;
}

bool loadMaterials(const char *assetRoot, const char *table, const char *archivePath, u32 corners,
                          CityBatch *batches, u32 capacity, u32 *batchCount, bool shareLoose, bool allowMipmaps,
                          RaceLoadView *view, RaceLoadStage stage, RaceLoadControl *load,
                          const uint32_t *expectedMaterialsCrc)
{
	*batchCount = 0;
	if (!pollRaceLoad(load)) return false;
	TextureLoadTiming timing = {0};
	u64 loadStarted = svcGetSystemTick();
	const double msPerTick = 1000.0 / SYSCLOCK_ARM11;
	FILE *f = fopen(table, "rb");
	u64 tableIoTicks = svcGetSystemTick() - loadStarted;
	if (!f) {
		if (pollRaceLoad(load))
			diagLog("TEXF table-open table=%s ms=%.1f result=error", table,
			        (svcGetSystemTick() - loadStarted) * msPerTick);
		return false;
	}
	/* The table is read sequentially, interleaved with many texture opens. */
	const size_t tableBufferSize = 16u * 1024u;
	char *tableBuffer = malloc(tableBufferSize);
	bool tableBuffered = tableBuffer && setvbuf(f, tableBuffer, _IOFBF, tableBufferSize) == 0;
	FILE *archive = NULL;
	char *archiveBuffer = NULL;
	unsigned archiveBufferBytes = 0;
	uint32_t archiveInfo[2] = {0};  /* material row count and exact table CRC */
	uint32_t tableCrc = 0;
	bool ok = pollRaceLoad(load);
	if (ok && archivePath) {
		char magic[4];
		u64 started = svcGetSystemTick();
		archive = fopen(archivePath, "rb");
		timing.ioTicks += svcGetSystemTick() - started;
		if (archive) {
			/* Keep read-ahead in ordinary heap memory for this sequential stream. The console log of 5 Dec shows each SD
			 * request costing about 5 ms plus 0.13 ms per KB (64 KB: 13 ms, 119 KB: 20 ms), so 64 KB requests moved the
			 * 12.6 MB archive at 4.8 MB/s (stdio_ms=2628); 256 KB requests need a quarter of the requests. Falls back
			 * to 64 KB when the larger block cannot be had. */
			static const size_t bufferSizes[] = {256u * 1024u, 64u * 1024u};
			for (unsigned i = 0; i < sizeof bufferSizes / sizeof bufferSizes[0] && !archiveBufferBytes; i++) {
				archiveBuffer = malloc(bufferSizes[i]);
				if (archiveBuffer && setvbuf(archive, archiveBuffer, _IOFBF, bufferSizes[i]) == 0) {
					archiveBufferBytes = (unsigned)bufferSizes[i];
				} else {
					free(archiveBuffer);
					archiveBuffer = NULL;
				}
			}
		}
		ok = archive && pollRaceLoad(load);
		if (ok) {
			started = svcGetSystemTick();
			ok = fread(magic, sizeof magic, 1, archive) == 1;
			timing.ioTicks += svcGetSystemTick() - started;
			ok = ok && !memcmp(magic, "MTX1", 4);
		}
		if (ok) {
			started = svcGetSystemTick();
			ok = fread(archiveInfo, sizeof archiveInfo, 1, archive) == 1;
			timing.ioTicks += svcGetSystemTick() - started;
			ok = ok && archiveInfo[0] && archiveInfo[0] <= capacity;
		}
	}
	char line[256], relative[192], path[256];
	struct { char path[sizeof relative]; uint32_t headerCrc; } *loose = ok && shareLoose && !archive
	    ? malloc((size_t)capacity * sizeof *loose) : NULL;
	uint32_t materialsCrc = 0;
	u32 first, count, next = 0;
	u32 loaded = 0, textures = 0;
	bool header = false;
	if (ok && pollRaceLoad(load)) {
		const u64 started = svcGetSystemTick();
		header = fgets(line, sizeof line, f) != NULL;
		tableIoTicks += svcGetSystemTick() - started;
	}
	bool version2 = header && !strcmp(line,"MSRM2\n");
	bool version3 = header && !strcmp(line,"MSRM3\n");
	ok = header && (version2 || version3 || !strcmp(line, "MSRM1\n"));
	if (ok && archive) tableCrc = packCrc32(0, line, strlen(line));
	if (ok && expectedMaterialsCrc) materialsCrc = packCrc32(0,line,strlen(line));
	while (ok && pollRaceLoad(load)) {
		const u64 started = svcGetSystemTick();
		const bool haveLine = fgets(line, sizeof line, f) != NULL;
		tableIoTicks += svcGetSystemTick() - started;
		if (!haveLine) break;
		unsigned mode=1, twoSided=0;
		if (loaded == capacity ||
		    (version3 ? sscanf(line,"%"SCNu32" %"SCNu32" %191s %u %u",&first,&count,relative,&mode,&twoSided)!=5 :
		     version2 ? sscanf(line,"%"SCNu32" %"SCNu32" %191s %u",&first,&count,relative,&mode)!=4 :
		                sscanf(line, "%"SCNu32" %"SCNu32" %191s", &first, &count, relative)!=3) ||
		    mode>2 || twoSided>1 ||
		    first != next || !count || count % 3 || count > corners - next ||
		    !validAssetRelativePath(relative)) { ok = false; break; }
		CityBatch *b = &batches[loaded];
		uint32_t headerCrc = 0;
		C3D_Tex *texture = &b->ownedTexture;
		if (archive) {
			uint32_t pathCrc;
			if (loaded >= archiveInfo[0] || !strchr(line, '\n')) { ok = false; break; }
			u64 started = svcGetSystemTick();
			bool pathRead = fread(&pathCrc, sizeof pathCrc, 1, archive) == 1;
			timing.ioTicks += svcGetSystemTick() - started;
			if (!pathRead ||
			    pathCrc != packCrc32(0, relative, strlen(relative)) ||
			    !loadTexfRecord(archive, texture, false, allowMipmaps, &timing, load, NULL)) { ok = false; break; }
			tableCrc = packCrc32(tableCrc, line, strlen(line));
		} else {
			if (loose) {
				for (u32 i = 0; i < loaded; i++) {
					if (strcmp(loose[i].path, relative) != 0) continue;
					texture = batches[i].texture;
					headerCrc = loose[i].headerCrc;
					break;
				}
				strcpy(loose[loaded].path, relative);
			}
			if (texture == &b->ownedTexture) {
				int length=snprintf(path,sizeof path,"%s%s",assetRoot,relative);
				if (length<0 || (size_t)length>=sizeof path ||
				    !readTexfFile(path, texture, allowMipmaps, &timing, load, expectedMaterialsCrc ? &headerCrc : NULL)) {
					if (pollRaceLoad(load))
						diagLog("TEXF loose material failed table=%s row=%lu file=%s",
						        table, (unsigned long)loaded+1, relative);
					ok = false;
					break;
				}
			}
			if (loose) loose[loaded].headerCrc=headerCrc;
			if (expectedMaterialsCrc) {
				materialsCrc=packCrc32(materialsCrc,line,strlen(line));
				materialsCrc=packCrc32(materialsCrc,&headerCrc,sizeof headerCrc);
			}
		}
		b->texture = texture;
		if (ownsMaterialTexture(b)) textures++;
		b->first = first; b->count = count; b->mode=mode;
		b->explicitMode=version2 || version3;
		b->twoSided=twoSided!=0;
		b->explicitTwoSided=version3;
		loaded++;
		next += count;
		diagProgress();
		drawRaceLoad(view, stage, loaded);
	}
	free(loose);
	ok = ok && pollRaceLoad(load) && !ferror(f) && next == corners;
	if (ok && expectedMaterialsCrc && materialsCrc != *expectedMaterialsCrc) {
		diagLog("CAR materials mismatch expected=%08lx packed=%08lx",
		        (unsigned long)*expectedMaterialsCrc,(unsigned long)materialsCrc);
		ok=false;
	}
	const u64 tableCloseStarted = svcGetSystemTick();
	if (fclose(f) != 0) ok = false;
	tableIoTicks += svcGetSystemTick() - tableCloseStarted;
	free(tableBuffer);
	if (archive) {
		u64 started = svcGetSystemTick();
		ok = ok && loaded == archiveInfo[0] && tableCrc == archiveInfo[1] &&
		     fgetc(archive) == EOF && !ferror(archive);
		if (fclose(archive) != 0) ok = false;
		timing.ioTicks += svcGetSystemTick() - started;
	}
	free(archiveBuffer);
	u32 calls = 0;
	u64 flushTicks = 0;
	if (ok && pollRaceLoad(load)) {
		u64 started = svcGetSystemTick();
		ok = flushMaterialTextures(batches, loaded, &calls, load);
		flushTicks = svcGetSystemTick() - started;
	}
	const bool cancelled = !pollRaceLoad(load);
	ok = ok && !cancelled;
	const u64 loadTicks = svcGetSystemTick() - loadStarted;
	if (!archivePath) {
		diagLog("TEXF loose-io table=%s open_attempts=%lu open_ms=%.1f read_ms=%.1f close_ms=%.1f",
		        table, (unsigned long)timing.openAttempts, timing.openTicks * msPerTick,
		        (timing.ioTicks - timing.openTicks - timing.closeTicks) * msPerTick, timing.closeTicks * msPerTick);
	}
	diagLog("TEXF TABLE table=%s buffer_bytes=%u stdio_ms=%.1f",
	        table, tableBuffered ? (unsigned)tableBufferSize : 0u, tableIoTicks * msPerTick);
	diagLog("TEXF load table=%s source=%s archive_buffer_bytes=%u batches=%lu textures=%lu payload_bytes=%zu"
	        " stdio_ms=%.1f alloc_ms=%.1f payload_crc_ms=%.1f cache_ms=%.1f cache_calls=%lu total_ms=%.1f result=%s",
	        table, archivePath ? "mtx1" : "loose", archiveBufferBytes, (unsigned long)loaded,
	        (unsigned long)textures, timing.payloadBytes, timing.ioTicks * msPerTick, timing.allocTicks * msPerTick,
	        timing.crcTicks * msPerTick, flushTicks * msPerTick, (unsigned long)calls,
	        loadTicks * msPerTick, cancelled ? "cancelled" : ok ? "ok" : "error");
	if (!ok) freeMaterials(batches, &loaded);
	*batchCount=loaded;
	return ok;
}

bool describeBufInfo(C3D_BufInfo *bi, const fpos *pos, const fuv *uv, const fcol *col)
{
	BufInfo_Init(bi);
	return BufInfo_Add(bi, pos, sizeof *pos, 1, 0x0) >= 0 &&
	       BufInfo_Add(bi, uv,  sizeof *uv,  1, 0x1) >= 0 &&
	       BufInfo_Add(bi, col, sizeof *col, 1, 0x2) >= 0;
}

bool setupBufInfo(C3D_BufInfo *bi, const fpos *pos, const fuv *uv, const fcol *col, u32 count)
{
	return describeBufInfo(bi, pos, uv, col) &&
	       R_SUCCEEDED(GSPGPU_FlushDataCache(pos, count * sizeof *pos)) &&
	       R_SUCCEEDED(GSPGPU_FlushDataCache(uv,  count * sizeof *uv)) &&
	       R_SUCCEEDED(GSPGPU_FlushDataCache(col, count * sizeof *col));
}
#endif
