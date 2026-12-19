/* render_vram.c: see render_vram.h. */
#ifdef __3DS__
#include "render_vram.h"
#include "diag.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Left free for whatever asks for video memory later. */
#define VRAM_RESERVE (64u * 1024u)
enum { VRAM_TEXTURES = 1100 };   /* the city's materials, the car's and the sky */

static struct { C3D_Tex *tex; void *pixels; u32 bytes; } moved[VRAM_TEXTURES];
static u32 movedCount, movedBytes, movedEtc1, movedMipmapped, refused;
/* One upload buffer for the restore, as large as the largest moved texture, so that a resume allocates nothing. */
static void *staging;
static u32 stagingBytes;
static u32 reserve = VRAM_RESERVE;

void renderVramReserve(u32 bytes)
{
	reserve = bytes > VRAM_RESERVE ? bytes : VRAM_RESERVE;
}

/* F9 console A/B: an optional file vram_budget.txt in the pack folder holds the most bytes of textures to move to video
 * memory (0: none, so every texture stays in linear memory). Absent or unreadable: no limit. The RENDER VRAM line logs
 * the budget, so two runs (file absent, file "0") with the same drive answer what the left-out textures cost. */
static long budgetBytes(void)
{
	static long cached = -2;
	if (cached != -2) return cached;
	cached = -1;
	FILE *f = fopen("sdmc:/3ds/msr3ds/vram_budget.txt", "rb");
	if (f) {
		long v;
		if (fscanf(f, "%ld", &v) == 1 && v >= 0) cached = v;
		fclose(f);
	}
	return cached;
}

bool renderVramPlace(C3D_Tex *tex)
{
	if (!tex || !tex->data || movedCount == VRAM_TEXTURES) return false;
	u32 bytes;
	const void *linear = C3D_Tex2DGetImagePtr(tex, -1, &bytes);
	for (u32 i = 0; i < movedCount; i++)
		if (moved[i].tex == tex) return false;
	const long budget = budgetBytes();
	if (budget >= 0 && (long)(movedBytes + bytes) > budget) {
		if (reserve == VRAM_RESERVE) refused++;
		return false;
	}
	const u32 free_ = vramSpaceFree();
	if (!linear || !bytes || free_ < bytes || free_ - bytes < reserve) {
		if (reserve == VRAM_RESERVE) refused++;
		return false;
	}
	void *pixels = malloc(bytes);
	if (!pixels) return false;
	if (bytes > stagingBytes) {
		void *larger = linearAlloc(bytes);
		if (!larger) {
			free(pixels);
			return false;
		}
		if (staging) linearFree(staging);
		staging = larger;
		stagingBytes = bytes;
	}
	C3D_Tex video;
	const C3D_TexInitParams params = {
		.width = tex->width, .height = tex->height, .maxLevel = tex->maxLevel,
		.format = tex->fmt, .type = GPU_TEX_2D, .onVram = true,
	};
	if (!C3D_TexInitWithParams(&video, NULL, params)) {
		free(pixels);
		refused++;
		return false;
	}
	video.param = tex->param;
	video.border = tex->border;
	video.lodBias = tex->lodBias;
	memcpy(pixels, linear, bytes);
	/* The loader wrote the linear copy back to memory already; level -1 transfers all mip levels together. */
	C3D_TexLoadImage(&video, linear, GPU_TEXFACE_2D, -1);
	C3D_TexDelete(tex);
	*tex = video;
	moved[movedCount].tex = tex;
	moved[movedCount].pixels = pixels;
	moved[movedCount].bytes = bytes;
	movedCount++;
	movedBytes += bytes;
	if (tex->fmt == GPU_ETC1 || tex->fmt == GPU_ETC1A4) movedEtc1++;
	if (tex->maxLevel) movedMipmapped++;
	return true;
}

void renderVramLog(void)
{
	diagLog("RENDER VRAM textures=%lu etc1=%lu mipmapped=%lu bytes=%lu left_out=%lu free=%lu budget=%ld",
	        (unsigned long)movedCount, (unsigned long)movedEtc1, (unsigned long)movedMipmapped,
	        (unsigned long)movedBytes, (unsigned long)refused, (unsigned long)vramSpaceFree(), budgetBytes());
}

void renderVramRestore(void)
{
	for (u32 i = 0; i < movedCount; i++) {
		memcpy(staging, moved[i].pixels, moved[i].bytes);
		if (R_FAILED(GSPGPU_FlushDataCache(staging, moved[i].bytes))) {
			diagLog("RENDER VRAM restore failed: cache write-back");
			return;
		}
		C3D_TexLoadImage(moved[i].tex, staging, GPU_TEXFACE_2D, -1);
	}
	if (movedCount) diagLog("RENDER VRAM restored textures=%lu bytes=%lu", (unsigned long)movedCount,
	                        (unsigned long)movedBytes);
}

void renderVramRelease(void)
{
	for (u32 i = 0; i < movedCount; i++) free(moved[i].pixels);
	movedCount = movedBytes = movedEtc1 = movedMipmapped = refused = 0;
	if (staging) linearFree(staging);
	staging = NULL;
	stagingBytes = 0;
}
#endif
