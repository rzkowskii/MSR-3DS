/* load_view.c: see load_view.h. Software drawing into the 3DS bottom framebuffer (240x320, column-major, rotated). */
#ifdef __3DS__
#include "load_view.h"
#include <3ds.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W 320
#define H 240
static u16 *g_bg;                 /* dimmed RGB565, W*H, row-major top-first; NULL = plain dark fill */
static bool g_bgTried;

/* classic 5x7 column font, ASCII 0x20..0x5A (upper case only) */
static const u8 FONT[59][5] = {
	{0,0,0,0,0},{0,0,0x5F,0,0},{0,7,0,7,0},{0x14,0x7F,0x14,0x7F,0x14},{0x24,0x2A,0x7F,0x2A,0x12},{0x23,0x13,8,0x64,0x62},
	{0x36,0x49,0x55,0x22,0x50},{0,5,3,0,0},{0,0x1C,0x22,0x41,0},{0,0x41,0x22,0x1C,0},{0x14,8,0x3E,8,0x14},{8,8,0x3E,8,8},
	{0,0x50,0x30,0,0},{8,8,8,8,8},{0,0x60,0x60,0,0},{0x20,0x10,8,4,2},{0x3E,0x51,0x49,0x45,0x3E},{0,0x42,0x7F,0x40,0},
	{0x42,0x61,0x51,0x49,0x46},{0x21,0x41,0x45,0x4B,0x31},{0x18,0x14,0x12,0x7F,0x10},{0x27,0x45,0x45,0x45,0x39},
	{0x3C,0x4A,0x49,0x49,0x30},{1,0x71,9,5,3},{0x36,0x49,0x49,0x49,0x36},{6,0x49,0x49,0x29,0x1E},{0,0x36,0x36,0,0},
	{0,0x56,0x36,0,0},{8,0x14,0x22,0x41,0},{0x14,0x14,0x14,0x14,0x14},{0,0x41,0x22,0x14,8},{2,1,0x51,9,6},
	{0x32,0x49,0x79,0x41,0x3E},{0x7E,0x11,0x11,0x11,0x7E},{0x7F,0x49,0x49,0x49,0x36},{0x3E,0x41,0x41,0x41,0x22},
	{0x7F,0x41,0x41,0x22,0x1C},{0x7F,0x49,0x49,0x49,0x41},{0x7F,9,9,9,1},{0x3E,0x41,0x49,0x49,0x7A},{0x7F,8,8,8,0x7F},
	{0,0x41,0x7F,0x41,0},{0x20,0x40,0x41,0x3F,1},{0x7F,8,0x14,0x22,0x41},{0x7F,0x40,0x40,0x40,0x40},{0x7F,2,0x0C,2,0x7F},
	{0x7F,4,8,0x10,0x7F},{0x3E,0x41,0x41,0x41,0x3E},{0x7F,9,9,9,6},{0x3E,0x41,0x51,0x21,0x5E},{0x7F,9,0x19,0x29,0x46},
	{0x46,0x49,0x49,0x49,0x31},{1,1,0x7F,1,1},{0x3F,0x40,0x40,0x40,0x3F},{0x1F,0x20,0x40,0x20,0x1F},{0x3F,0x40,0x38,0x40,0x3F},
	{0x63,0x14,8,0x14,0x63},{7,8,0x70,8,7},{0x61,0x51,0x49,0x45,0x43},
};

static unsigned mort(unsigned x, unsigned y)
{
	unsigned m = 0;
	for (unsigned b = 0; b < 3; b++) m |= (((x >> b) & 1u) << (2 * b)) | (((y >> b) & 1u) << (2 * b + 1));
	return m;
}

static void loadBackground(const char *root)
{
	if (g_bgTried) return;
	g_bgTried = true;
	char path[160];
	snprintf(path, sizeof path, "%sbg/PIC_LOAD.b.msbg", root);
	FILE *f = fopen(path, "rb");
	if (!f) return;
	u8 hdr[12];
	u8 *tex = malloc(512 * 256 * 2);
	g_bg = malloc((size_t)W * H * sizeof(u16));
	bool ok = tex && g_bg && fread(hdr, 1, sizeof hdr, f) == sizeof hdr && !memcmp(hdr, "MSBG", 4) &&
	          (hdr[4] | hdr[5] << 8) == W && (hdr[6] | hdr[7] << 8) == H &&
	          fread(tex, 1, 512 * 256 * 2, f) == 512 * 256 * 2;
	fclose(f);
	if (ok) {
		for (unsigned y = 0; y < H; y++)
			for (unsigned x = 0; x < W; x++) {
				unsigned sy = 256 - H + y;
				const u8 *p = tex + ((((sy >> 3) * 64 + (x >> 3)) * 64) + mort(x & 7, sy & 7)) * 2;
				u16 v = (u16)(p[0] | p[1] << 8);
				unsigned r = (v >> 11) * 55 / 100, g = ((v >> 5) & 63) * 55 / 100, b = (v & 31) * 55 / 100;
				g_bg[y * W + x] = (u16)(r << 11 | g << 5 | b);
			}
	} else { free(g_bg); g_bg = NULL; }
	free(tex);
}

void loadViewRelease(void)
{
	free(g_bg);
	g_bg = NULL;
	g_bgTried = false;
}

typedef struct { u8 *fb; GSPGPU_FramebufferFormat fmt; unsigned bpp; } Surf;

static void put(const Surf *s, int x, int y, unsigned r, unsigned g, unsigned b)
{
	if (x < 0 || y < 0 || x >= W || y >= H) return;
	u8 *p = s->fb + ((unsigned)x * H + (H - 1 - (unsigned)y)) * s->bpp;
	switch (s->fmt) {
	case GSP_BGR8_OES: p[0] = (u8)b; p[1] = (u8)g; p[2] = (u8)r; break;
	case GSP_RGBA8_OES: p[0] = 0xff; p[1] = (u8)b; p[2] = (u8)g; p[3] = (u8)r; break;
	default: *(u16 *)p = (u16)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)); break;   /* RGB565 */
	}
}

static void rectA(const Surf *s, int x, int y, int w, int h, unsigned r, unsigned g, unsigned b, unsigned a)
{
	for (int j = y; j < y + h; j++)
		for (int i = x; i < x + w; i++) {
			if (i < 0 || j < 0 || i >= W || j >= H) continue;
			u8 *p = s->fb + ((unsigned)i * H + (H - 1 - (unsigned)j)) * s->bpp;
			unsigned dr, dg, db;
			switch (s->fmt) {
			case GSP_BGR8_OES: db = p[0]; dg = p[1]; dr = p[2]; break;
			case GSP_RGBA8_OES: db = p[1]; dg = p[2]; dr = p[3]; break;
			default: { u16 v = *(u16 *)p; dr = (v >> 11) << 3; dg = ((v >> 5) & 63) << 2; db = (v & 31) << 3; }
			}
			put(s, i, j, (dr * (255 - a) + r * a) / 255, (dg * (255 - a) + g * a) / 255, (db * (255 - a) + b * a) / 255);
		}
}

static int textW(const char *t, int sc) { return (int)strlen(t) * 6 * sc; }

static void text(const Surf *s, int x, int y, int sc, const char *t, unsigned r, unsigned g, unsigned b)
{
	for (; *t; t++, x += 6 * sc) {
		int c = toupper((unsigned char)*t);
		if (c < 0x20 || c > 0x5A) c = '?';
		const u8 *col = FONT[c - 0x20];
		for (int cx = 0; cx < 5; cx++)
			for (int cy = 0; cy < 7; cy++)
				if (col[cx] & (1 << cy))
					for (int dy = 0; dy < sc; dy++)
						for (int dx = 0; dx < sc; dx++) put(s, x + cx * sc + dx, y + cy * sc + dy, r, g, b);
	}
}

static void fit(char *out, size_t n, const char *in, int sc, int maxW)
{
	snprintf(out, n, "%s", in ? in : "");
	while (*out && textW(out, sc) > maxW) out[strlen(out) - 1] = '\0';
}

bool loadViewDraw(const char *root, const char *circuit, const char *name, const char *stage, int stageIndex,
                  const char *detail, bool touchHint)
{
	u16 fw = 0, fh = 0;
	Surf s = {.fb = gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, &fw, &fh), .fmt = gfxGetScreenFormat(GFX_BOTTOM)};
	s.bpp = gspGetBytesPerPixel(s.fmt);
	if (!s.fb || fw != H || fh != W || (s.fmt != GSP_BGR8_OES && s.fmt != GSP_RGBA8_OES && s.fmt != GSP_RGB565_OES)) return false;
	loadBackground(root);
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++) {
			unsigned r = 8, g = 12, b = 22;
			if (g_bg) { u16 v = g_bg[y * W + x]; r = (v >> 11) << 3; g = ((v >> 5) & 63) << 2; b = (v & 31) << 3; }
			put(&s, x, y, r, g, b);
		}
	/* header tab, as on the menu pages */
	rectA(&s, 0, 14, 190, 28, 5, 10, 20, 190);
	rectA(&s, 10, 19, 5, 18, 212, 38, 44, 255);
	text(&s, 26, 21, 2, "LOADING RACE", 255, 255, 255);
	/* panel */
	rectA(&s, 14, 70, 292, 112, 5, 10, 20, 190);
	rectA(&s, 14, 70, 292, 1, 106, 128, 160, 120);
	char buf[40];
	fit(buf, sizeof buf, circuit, 2, 268);
	text(&s, 26, 82, 2, buf, 255, 255, 255);
	if (name && circuit && strcmp(name, circuit)) {
		fit(buf, sizeof buf, name, 1, 268);
		text(&s, 26, 102, 1, buf, 170, 180, 196);
	}
	fit(buf, sizeof buf, stage, 2, 268);
	text(&s, 26, 120, 2, buf, 120, 210, 255);
	if (detail && *detail) {
		fit(buf, sizeof buf, detail, 1, 268);
		text(&s, 26, 140, 1, buf, 170, 180, 196);
	}
	/* progress bar */
	int fill = 268 * (stageIndex + 1) / LOAD_VIEW_STAGE_TOTAL;
	if (fill > 268) fill = 268;
	rectA(&s, 26, 158, 268, 10, 0, 0, 0, 160);
	for (int x = 0; x < fill; x++) rectA(&s, 26 + x, 158, 1, 10, 212 - x / 6, 38, 44, 255);
	if (touchHint) {
		rectA(&s, 10, 208, 130, 26, 5, 10, 20, 190);
		text(&s, 20, 217, 1, "TAP OR B TO CANCEL", 230, 234, 242);
	}
	return true;
}
#endif
