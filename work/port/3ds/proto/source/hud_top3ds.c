#ifdef __3DS__
#include "hud_top3ds.h"
#include "camera_flyby.h"
#include "diag.h"
#include <citro2d.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { char magic[4]; u16 version, picafmt, w, h, bpp, tiling; u32 length, crc; } TexfHdr;
_Static_assert(sizeof(TexfHdr) == 24, "TEXF header size");

static HudFontSet g_fs;
static HudGfx g_gfx;
static C3D_Tex g_tex[HUD_MAX_PAGES];
static bool g_texOk[HUD_MAX_PAGES];
static u8 *g_blob;
static bool g_open;
static char g_error[64] = "not opened";
static bool g_clipOn;
static float g_cx0, g_cy0, g_cx1, g_cy1;
/* The strings of the frame being composed; logged when their wording changes (digits ignored), a few times a race. */
#define TRACE_LINES 24
static char g_frame[360];
static size_t g_frameUsed;
static u32 g_frameHash, g_loggedHash;
static int g_traced;
#define ATTRACT_BANNER_SLOTS 6
static char g_attractBanners[ATTRACT_BANNER_SLOTS][64];
static bool g_attractHasBanners;

static void gText(void *ctx, int anchor, int x, int y, const char *s)
{
	(void)ctx;
	for (const char *c = s; *c; c++) if (*c < '0' || *c > '9') g_frameHash = (g_frameHash ^ (u8)*c) * 16777619u;
	g_frameHash = (g_frameHash ^ (u32)x) * 16777619u;
	int n = snprintf(g_frame + g_frameUsed, sizeof g_frame - g_frameUsed, " %c%d,%d[%s]", "LRC"[anchor % 3], x, y, s);
	if (n > 0) g_frameUsed += (size_t)n < sizeof g_frame - g_frameUsed ? (size_t)n : sizeof g_frame - g_frameUsed - 1;
}

const char *hudTop3dsError(void) { return g_error; }

static u32 crc32(const u8 *d, size_t n)
{
	u32 c = 0xffffffffu;
	for (size_t i = 0; i < n; i++) {
		c ^= d[i];
		for (int b = 0; b < 8; b++) c = (c & 1) ? (c >> 1) ^ 0xedb88320u : c >> 1;
	}
	return ~c;
}

static void joinPath(char *out, size_t n, const char *dir, const char *name)
{
	size_t l = strlen(dir);
	snprintf(out, n, "%s%s%s", dir, (l && dir[l - 1] == '/') ? "" : "/", name);
}

static void loadAttractBanners(const char *dir)
{
	g_attractHasBanners = false;
	memset(g_attractBanners, 0, sizeof g_attractBanners);
	char path[256];
	joinPath(path, sizeof path, dir, "hud_attract.txt");
	FILE *f = fopen(path, "r");
	if (!f) return;
	int loaded = 0;
	for (int i = 0; i < ATTRACT_BANNER_SLOTS && fgets(g_attractBanners[i], sizeof g_attractBanners[i], f); i++) {
		size_t l = strlen(g_attractBanners[i]);
		while (l > 0 && (g_attractBanners[i][l - 1] == '\n' || g_attractBanners[i][l - 1] == '\r'))
			g_attractBanners[i][--l] = '\0';
		if (l > 0) loaded++;
	}
	fclose(f);
	g_attractHasBanners = loaded == ATTRACT_BANNER_SLOTS;
}

static bool loadPage(const char *dir, int i)
{
	char path[256], name[32];
	snprintf(name, sizeof name, "hud_page%d.texf", i);
	joinPath(path, sizeof path, dir, name);
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	TexfHdr h;
	if (fread(&h, sizeof h, 1, f) != 1 || memcmp(h.magic, "TEXF", 4) || h.version != 1 ||
	    (h.picafmt != 2 && h.picafmt != 3) ||
	    h.bpp != 2 || h.tiling != 1 || h.w < 8 || h.w > 1024 || h.h < 8 || h.h > 1024 ||
	    (h.w & (h.w - 1)) || (h.h & (h.h - 1)) || h.length != (u32)h.w * h.h * 2) {
		fclose(f);
		return false;
	}
	const GPU_TEXCOLOR fmt = h.picafmt == 3 ? GPU_RGB565 : GPU_RGBA4;
	if (!C3D_TexInit(&g_tex[i], h.w, h.h, fmt)) { fclose(f); return false; }
	bool ok = fread(g_tex[i].data, 1, h.length, f) == h.length && fgetc(f) == EOF && !ferror(f) &&
	          crc32(g_tex[i].data, h.length) == h.crc;
	fclose(f);
	if (!ok) { C3D_TexDelete(&g_tex[i]); return false; }
	C3D_TexFlush(&g_tex[i]);
	C3D_TexSetFilter(&g_tex[i], GPU_LINEAR, GPU_LINEAR);
	g_fs.pages[i].fmt = h.picafmt == 3 ? 0 : 2; g_fs.pages[i].w = h.w; g_fs.pages[i].h = h.h;
	return true;
}

static void drawSub(int page, int sx, int sy, int sw, int sh, float dx, float dy, float dw, float dh,
                    const C2D_ImageTint *tint)
{
	if (page < 0 || page >= HUD_MAX_PAGES || !g_texOk[page] || dw <= 0.0f || dh <= 0.0f) return;
	float u0 = (float)sx, v0 = (float)sy, u1 = (float)(sx + sw), v1 = (float)(sy + sh);
	if (g_clipOn) {
		const float x0 = dx < g_cx0 ? g_cx0 : dx, y0 = dy < g_cy0 ? g_cy0 : dy;
		const float x1 = dx + dw > g_cx1 ? g_cx1 : dx + dw, y1 = dy + dh > g_cy1 ? g_cy1 : dy + dh;
		if (x1 <= x0 || y1 <= y0) return;
		u0 = (float)sx + (x0 - dx) * (float)sw / dw;
		u1 = (float)sx + (x1 - dx) * (float)sw / dw;
		v0 = (float)sy + (y0 - dy) * (float)sh / dh;
		v1 = (float)sy + (y1 - dy) * (float)sh / dh;
		dx = x0; dy = y0; dw = x1 - x0; dh = y1 - y0;
	}
	const C3D_Tex *t = &g_tex[page];
	Tex3DS_SubTexture st = { (u16)sw, (u16)sh, u0 / t->width, 1.0f - v0 / t->height,
	                         u1 / t->width, 1.0f - v1 / t->height };
	C2D_Image img = { (C3D_Tex *)t, &st };
	const C2D_DrawParams params = { { dx, dy, dw, dh }, { 0.0f, 0.0f }, 0.5f, 0.0f };
	C2D_DrawImage(img, &params, tint);
}

static void gGlyph(void *ctx, int page, int sx, int sy, int sw, int sh, float dx, float dy, float dw, float dh,
                   uint32_t rgb, int alpha)
{
	(void)ctx;
	C2D_ImageTint tint;
	C2D_PlainImageTint(&tint, C2D_Color32((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255, alpha), 1.0f);
	drawSub(page, sx, sy, sw, sh, dx, dy, dw, dh, &tint);
}

static void gSprite(void *ctx, int page, int sx, int sy, int sw, int sh, float dx, float dy, float dw, float dh,
                    uint32_t rgb, int alpha)
{
	(void)ctx;
	C2D_ImageTint tint;
	C2D_PlainImageTint(&tint, C2D_Color32((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255, alpha), 1.0f);
	drawSub(page, sx, sy, sw, sh, dx, dy, dw, dh, &tint);
}

static void gTriangle(void *ctx, const float xy[6], const uint32_t rgb[3])
{
	(void)ctx;
	u32 c[3];
	for (int i = 0; i < 3; i++) c[i] = C2D_Color32((rgb[i] >> 16) & 255, (rgb[i] >> 8) & 255, rgb[i] & 255, 255);
	C2D_DrawTriangle(xy[0], xy[1], c[0], xy[2], xy[3], c[1], xy[4], xy[5], c[2], 0.5f);
}

static void gRect(void *ctx, float dx, float dy, float dw, float dh, uint32_t rgb, int alpha)
{
	(void)ctx;
	if (dw <= 0.0f || dh <= 0.0f || alpha <= 0) return;
	C2D_DrawRectSolid(dx, dy, 0.5f, dw, dh, C2D_Color32((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255, alpha));
}

static void gClip(void *ctx, int on, float x0, float y0, float x1, float y1)
{
	(void)ctx;
	g_clipOn = on != 0;
	g_cx0 = x0; g_cy0 = y0; g_cx1 = x1; g_cy1 = y1;
}

bool hudTop3dsOpen(const char *dir)
{
	if (g_open) return true;
	char path[256];
	joinPath(path, sizeof path, dir, "hud_fonts.bin");
	FILE *f = fopen(path, "rb");
	if (!f) { snprintf(g_error, sizeof g_error, "hud_fonts.bin not in the pack"); return false; }
	snprintf(g_error, sizeof g_error, "hud_fonts.bin unusable");
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (n < 16 || n > 65536) { fclose(f); return false; }
	g_blob = malloc((size_t)n);
	if (!g_blob || fread(g_blob, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(g_blob); g_blob = NULL; return false; }
	fclose(f);
	if (hud_fontset_load(&g_fs, g_blob, (size_t)n) || g_fs.nfonts < 3) { free(g_blob); g_blob = NULL; return false; }
	for (int i = 0; i < HUD_MAX_PAGES; i++) g_texOk[i] = loadPage(dir, i);
	if (!g_texOk[0] || !g_texOk[2] || !g_texOk[3]) {   /* page 0: HUD fonts, 2: countdown and Kudos art, 3: dial */
		snprintf(g_error, sizeof g_error, "hud_page%d.texf missing or damaged", !g_texOk[0] ? 0 : !g_texOk[2] ? 2 : 3);
		for (int i = 0; i < HUD_MAX_PAGES; i++) if (g_texOk[i]) { C3D_TexDelete(&g_tex[i]); g_texOk[i] = false; }
		free(g_blob); g_blob = NULL;
		return false;
	}
	g_fs.npages = HUD_MAX_PAGES;
	g_gfx.fs = &g_fs; g_gfx.ctx = NULL; g_gfx.glyph = gGlyph; g_gfx.sprite = gSprite; g_gfx.triangle = gTriangle;
	g_gfx.text = gText; g_gfx.rect = gRect; g_gfx.clip = gClip;
	g_traced = 0; g_loggedHash = 0; g_clipOn = false;
	loadAttractBanners(dir);
	g_open = true;
	return true;
}

void hudTop3dsClose(void)
{
	if (!g_open) return;
	for (int i = 0; i < HUD_MAX_PAGES; i++) if (g_texOk[i]) { C3D_TexDelete(&g_tex[i]); g_texOk[i] = false; }
	free(g_blob); g_blob = NULL;
	g_clipOn = false;
	g_attractHasBanners = false;
	memset(g_attractBanners, 0, sizeof g_attractBanners);
	g_open = false;
}

bool hudTop3dsReady(void) { return g_open; }

void hudTop3dsDraw(const HudState *st)
{
	if (!g_open || !st) return;
	g_clipOn = false;
	g_frameUsed = 0; g_frame[0] = '\0'; g_frameHash = 2166136261u;
	C2D_SetTintMode(C2D_TintMult);
	hud_compose_top(&g_gfx, st);
	C2D_SetTintMode(C2D_TintSolid);
	g_clipOn = false;
	if (g_frameHash != g_loggedHash && g_traced < TRACE_LINES) {
		g_loggedHash = g_frameHash;
		g_traced++;
		diagLog("HUD top mode=%d:%s", st->mode, g_frame);
	}
}

void hudTop3dsDrawFlyby(const char *city, const char *area, int hour, int minute)
{
	if (!g_open || !city || !*city || !area || !*area) return;
	char clk[12];
	flybyFormatClock(clk, hour, minute);
	g_clipOn = false;
	g_frameUsed = 0; g_frame[0] = '\0'; g_frameHash = 2166136261u;
	C2D_SetTintMode(C2D_TintMult);
	hud_compose_flyby_top(&g_gfx, city, area, clk);
	C2D_SetTintMode(C2D_TintSolid);
	g_clipOn = false;
	if (g_frameHash != g_loggedHash && g_traced < TRACE_LINES) {
		g_loggedHash = g_frameHash;
		g_traced++;
		diagLog("HUD flyby:%s", g_frame);
	}
}

void hudTop3dsDrawAttract(int bannerIndex, float bannerAlpha, bool showRecIcon, bool showPressStart)
{
	if (!g_open) return;
	char fallback[16] = "";
	const char *banner = NULL;
	if (bannerIndex >= 0 && bannerIndex < ATTRACT_BANNER_SLOTS && bannerAlpha > 0.0f) {
		snprintf(fallback, sizeof fallback, "DEMO %d", bannerIndex + 1);
		banner = (g_attractHasBanners && g_attractBanners[bannerIndex][0]) ? g_attractBanners[bannerIndex] : fallback;
	}
	g_clipOn = false;
	g_frameUsed = 0; g_frame[0] = '\0'; g_frameHash = 2166136261u;
	C2D_SetTintMode(C2D_TintMult);
	hud_compose_attract_top(&g_gfx, banner, bannerAlpha, showRecIcon ? 1 : 0, showPressStart ? 1 : 0);
	C2D_SetTintMode(C2D_TintSolid);
	g_clipOn = false;
#ifdef MSR_HOST_SCREEN_TEXT
	msrHostScreenText(0, 64.0f, 205.0f, "REC");
	if (showPressStart) msrHostScreenText(0, 336.0f, 205.0f, "PRESS START BUTTON");
	if (banner && bannerAlpha > 0.01f) {
		msrHostScreenText(0, 52.0f, 35.0f, banner);
		if (banner != fallback) msrHostScreenText(0, 52.0f, 35.0f, fallback);
	}
#endif
	if (g_frameHash != g_loggedHash && g_traced < TRACE_LINES) {
		g_loggedHash = g_frameHash;
		g_traced++;
		diagLog("HUD attract:%s", g_frame);
	}
}
#endif
