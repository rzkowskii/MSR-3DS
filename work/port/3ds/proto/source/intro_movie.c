/* intro_movie.c: see intro_movie.h. */
#include "intro_movie.h"

#include <stdlib.h>
#include <string.h>

static uint32_t rd32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

bool introMovieOpen(IntroMovieReader *r, const char *path)
{
	memset(r, 0, sizeof *r);
	if (!path || !*path) return false;
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	uint8_t h[INTRO_MOVIE_HDR_BYTES];
	if (fread(h, 1, sizeof h, f) != sizeof h || memcmp(h, INTRO_MOVIE_MAGIC, 4) != 0) {
		fclose(f);
		return false;
	}
	r->hdr.version = rd32(h + 4);
	r->hdr.width = rd32(h + 8);
	r->hdr.height = rd32(h + 12);
	r->hdr.fpsNum = rd32(h + 16);
	r->hdr.fpsDen = rd32(h + 20);
	r->hdr.frameCount = rd32(h + 24);
	r->hdr.audioRate = rd32(h + 28);
	r->hdr.audioChannels = rd32(h + 32);
	if (r->hdr.version != 1 || r->hdr.width == 0 || r->hdr.height == 0 ||
	    r->hdr.width > INTRO_MOVIE_MAX_W || r->hdr.height > INTRO_MOVIE_MAX_H ||
	    r->hdr.fpsNum == 0 || r->hdr.fpsDen == 0 || r->hdr.frameCount == 0) {
		fclose(f);
		memset(r, 0, sizeof *r);
		return false;
	}
	r->frameBytes = (size_t)r->hdr.width * (size_t)r->hdr.height * 2u;
	r->file = f;
	r->frameIndex = 0;
	return true;
}

bool introMovieReadFrame(IntroMovieReader *r, uint16_t *rgb565Out)
{
	if (!r || !r->file || !rgb565Out || r->frameIndex >= r->hdr.frameCount) return false;
	if (fread(rgb565Out, 1, r->frameBytes, r->file) != r->frameBytes) return false;
	r->frameIndex++;
	return true;
}

void introMovieClose(IntroMovieReader *r)
{
	if (!r) return;
	if (r->file) fclose(r->file);
	memset(r, 0, sizeof *r);
}

#ifdef __3DS__
#include <3ds.h>
#include <citro2d.h>
#include "diag.h"

#define INTRO_TEX_W 256u
#define INTRO_TEX_H 128u

static void swizzleRgb565(uint16_t *dst, const uint16_t *src, uint32_t w, uint32_t h)
{
	/* PICA200 8x8 tile Morton swizzle, rows stored from bottom of texture (last h rows). */
	static const uint8_t m[8] = {0, 1, 4, 5, 16, 17, 20, 21};
	const uint32_t tilesX = INTRO_TEX_W / 8u;
	memset(dst, 0, INTRO_TEX_W * INTRO_TEX_H * 2u);
	for (uint32_t y = 0; y < h && y < INTRO_TEX_H; y++) {
		const uint32_t ty = (INTRO_TEX_H - h) + y;
		const uint32_t rowTile = (ty >> 3) * tilesX;
		const uint32_t my = (uint32_t)(m[ty & 7u] << 1);
		const uint16_t *srow = src + (size_t)y * w;
		for (uint32_t x = 0; x < w && x < INTRO_TEX_W; x++) {
			const uint32_t off = (rowTile + (x >> 3)) * 64u + my + m[x & 7u];
			dst[off] = srow[x];
		}
	}
}

bool introMoviePlay3ds(const char *root)
{
	char path[256];
	snprintf(path, sizeof path, "%sintro/intro.msmv", root ? root : "");
	IntroMovieReader r;
	if (!introMovieOpen(&r, path)) return false;

	uint16_t *frameBuf = malloc(r.frameBytes);
	if (!frameBuf) { introMovieClose(&r); return false; }

	bool ok = C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
	if (!ok) { free(frameBuf); introMovieClose(&r); return false; }
	if (!C2D_Init(C2D_DEFAULT_MAX_OBJECTS)) {
		C3D_Fini(); free(frameBuf); introMovieClose(&r); return false;
	}
	C3D_RenderTarget *top = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, GPU_RB_DEPTH16);
	C3D_Tex tex;
	bool texOk = top && C3D_TexInit(&tex, INTRO_TEX_W, INTRO_TEX_H, GPU_RGB565);
	if (!texOk) {
		if (top) C3D_RenderTargetDelete(top);
		C2D_Fini(); C3D_Fini(); free(frameBuf); introMovieClose(&r);
		return false;
	}
	C3D_RenderTargetSetOutput(top, GFX_TOP, GFX_LEFT,
		GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) |
		GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) |
		GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
	C3D_TexSetFilter(&tex, GPU_LINEAR, GPU_LINEAR);
	C3D_TexSetWrap(&tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);

	Tex3DS_SubTexture sub = {
		(u16)r.hdr.width, (u16)r.hdr.height,
		0.0f, 1.0f,
		(float)r.hdr.width / (float)INTRO_TEX_W,
		1.0f - (float)r.hdr.height / (float)INTRO_TEX_H,
	};
	C2D_Image img = {&tex, &sub};
	/* D14: centred 4:3 (320x240) on the 400x240 top screen, black side pillars. */
	const C2D_DrawParams params = {{40.0f, 0.0f, 320.0f, 240.0f}, {0.0f, 0.0f}, 0.5f, 0.0f};

	diagLog("INTRO-MOVIE open %ux%u %u/%ufps frames=%u",
	        (unsigned)r.hdr.width, (unsigned)r.hdr.height,
	        (unsigned)r.hdr.fpsNum, (unsigned)r.hdr.fpsDen, (unsigned)r.hdr.frameCount);

	bool skipped = false;
	uint32_t displayed = 0;
	/* Pace 25 fps movie on 60 Hz display via fixed numerator/denominator accumulator. */
	uint32_t accum = 0;
	bool haveFrame = introMovieReadFrame(&r, frameBuf);
	if (haveFrame) {
		swizzleRgb565((uint16_t *)tex.data, frameBuf, r.hdr.width, r.hdr.height);
		C3D_TexFlush(&tex);
		displayed = 1;
	}
	while (haveFrame && aptMainLoop()) {
		hidScanInput();
		/* 1ST_READ.BIN 0x8c010266: any newly pressed digital button (or touch) skips the intro film. */
		if (hidKeysDown() != 0) {
			skipped = true;
			break;
		}
		if (C3D_FrameBegin(C3D_FRAME_SYNCDRAW)) {
			C2D_Prepare();
			C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));
			C2D_SceneBegin(top);
			C2D_DrawImage(img, &params, NULL);
			C3D_FrameEnd(0);
		}
		accum += r.hdr.fpsNum;
		while (accum >= 60u * r.hdr.fpsDen) {
			accum -= 60u * r.hdr.fpsDen;
			haveFrame = introMovieReadFrame(&r, frameBuf);
			if (!haveFrame) break;
			swizzleRgb565((uint16_t *)tex.data, frameBuf, r.hdr.width, r.hdr.height);
			C3D_TexFlush(&tex);
			displayed++;
		}
	}
	diagLog("INTRO-MOVIE %s displayed=%u/%u", skipped ? "skipped" : "finished",
	        (unsigned)displayed, (unsigned)r.hdr.frameCount);

	if (!aptShouldClose()) C3D_FrameSync();
	C3D_TexDelete(&tex);
	C3D_RenderTargetDelete(top);
	C2D_Fini();
	C3D_Fini();
	free(frameBuf);
	introMovieClose(&r);
	return true;
}
#endif
