/* 3DS glue of the original frontend (see menus_fe.h and menus_fe_draw.h). */
#ifdef __3DS__
#include "menus_fe.h"

#include <citro2d.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "diag.h"
#include "event_bonus.h"
#include "menus_fe_draw.h"

#define MENUS_FE_SCREEN(name) extern const MenusFeScreen name;
#include "menus_fe_screens.h"
#undef MENUS_FE_SCREEN
#define MENUS_FE_SCREEN(name) &name,
static const MenusFeScreen *const g_screens[] = {
#include "menus_fe_screens.h"
};
#undef MENUS_FE_SCREEN

#define BG_TEX_W 512
#define BG_TEX_H 256

typedef struct { char magic[4]; u16 version, picafmt, w, h, bpp, tiling; u32 length, crc; } TexfHdr;
_Static_assert(sizeof(TexfHdr) == 24, "TEXF header size");

static struct {
	bool open;
	char root[96];
	FePack pack;
	C3D_Tex page[FE_PAGES_TEX];
	u8 pageState[FE_PAGES_TEX];          /* 0 not tried, 1 loaded, 2 missing */
	C3D_Tex bg[2];
	bool bgInit[2];
	int bgId[2];
	Tex3DS_SubTexture bgSub[2];
	C2D_TextBuf text;
	const FePage *shown;
	unsigned tick;
	bool clocks, bigClock;
	uint32_t rand;
	int32_t homeGmt;
	bool broken;                         /* a pack file failed to load: the port's menus take over */
	bool brokenLogged;                   /* the "frame not drawn" line is written once */
	unsigned held;                       /* frames this page change has waited for its art */
	u64 heldSince;
	unsigned visits[FE_PAGES_MAX];       /* entries of each page since the frontend opened */
	struct { unsigned bg, image, rect, quad; } drawn;   /* citro2d calls that were accepted, this frame */
} g;

static const MenusFeScreen *screenFor(const MenusFlow *flow)
{
	if (g.broken) return NULL;
	for (unsigned i = 0; i < sizeof g_screens / sizeof g_screens[0]; i++)
		if (g_screens[i]->matches(flow)) return g_screens[i];
	return NULL;
}

bool menusFeReady(void) { return g.open && !g.broken; }

const char *menusFeNameDefault(int which)
{
	return g.open && which >= 0 && which < 3 ? g.pack.global.nameDefault[which] : "";
}

static void loadCancel(void);

bool menusFeCovers(const MenusFlow *flow)
{
	const MenusFeScreen *s = g.open ? screenFor(flow) : NULL;
	const bool covers = s && fePackPage(&g.pack, s->page);
	if (!covers) { g.shown = NULL; loadCancel(); }   /* the port's screen is up: the next original page is entered anew, and a read in flight is dropped (E125 Q4a) */
	return covers;
}

/* ---- files ---- */
static u8 *readFile(const char *name, size_t limit, size_t *size)
{
	char path[192];
	snprintf(path, sizeof path, "%sfe/%s", g.root, name);
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	u8 *data = NULL;
	long n = -1;
	if (!fseek(f, 0, SEEK_END)) n = ftell(f);
	if (n > 0 && (size_t)n <= limit && !fseek(f, 0, SEEK_SET)) {
		data = malloc((size_t)n);
		if (data && fread(data, 1, (size_t)n, f) != (size_t)n) { free(data); data = NULL; }
	}
	fclose(f);
	if (data) *size = (size_t)n;
	return data;
}

static u32 crcTable[256];

/* Running CRC-32 (state kept un-inverted), so a file can be checked as it is read in slices. */
static u32 crcUpdate(u32 c, const u8 *d, size_t n)
{
	if (!crcTable[1])
		for (u32 i = 0; i < 256; i++) {
			u32 v = i;
			for (int b = 0; b < 8; b++) v = (v & 1) ? (v >> 1) ^ 0xedb88320u : v >> 1;
			crcTable[i] = v;
		}
	for (size_t i = 0; i < n; i++) c = (c >> 8) ^ crcTable[(c ^ d[i]) & 255];
	return c;
}

/* A pack file that cannot be used makes every original page unreadable or wrong: give the screens
 * back to the port's menus instead of drawing a page with pieces missing. */
static void broken(const char *file)
{
	if (!g.broken) diagLog("FRONTEND-ART off, port menus stay: fe/%s missing or damaged", file);
	g.broken = true;
}

/* ---- art loading, spread over frames ----
 * A page change used to read the new backdrops (256 KB each) and the page's TEXF (up to 2 MB, checked with a
 * CRC-32) inside the first draw of the page: 190 to 340 ms in one frame (PAGEHITCH, T8 on Azahar). Now the draw
 * first runs a dry pass that only names what the page needs; the loader reads that in slices of LOAD_CHUNK within
 * a per-frame time budget; until everything is in, the frame is not drawn at all, so the screens keep the
 * previous page (no black frame). The CRC-32 is kept (it catches a truncated or damaged SD copy) and runs on each
 * slice as it arrives. No second texture is held: 0 KiB more than before. */
extern u64 msrHostWallTick(void) __attribute__((weak));
extern void msrHostReadDelay(size_t bytes) __attribute__((weak));   /* host only: an injected slow card */

#define LOAD_CHUNK 16384u
enum { LOAD_NONE, LOAD_PAGE, LOAD_BG };

static struct {
	int kind, idx, id;
	FILE *f;
	u8 *dst;
	u32 total, done, crc, want;
	unsigned w, h;
	char name[48];
} L;
static u64 g_deadline;   /* system tick at which this frame stops reading */

static u64 feNow(void) { return msrHostWallTick ? msrHostWallTick() : svcGetSystemTick(); }

static u64 loadBudgetTicks(void)
{
	unsigned ms = 8;
#ifdef MSR_HOST_SCREEN_TEXT
	const char *e = getenv("MSR_FE_LOAD_BUDGET_MS");   /* host: a huge value is the old all-at-once read */
	if (e && *e) ms = (unsigned)atoi(e);
#endif
	return (u64)SYSCLOCK_ARM11 / 1000u * ms;
}

static void loadClear(void)
{
	if (L.f) fclose(L.f);
	memset(&L, 0, sizeof L);
}

static void loadCancel(void)
{
	if (L.kind == LOAD_PAGE) { C3D_TexDelete(&g.page[L.idx]); g.pageState[L.idx] = 0; }
	if (L.kind == LOAD_BG) g.bgId[L.idx] = -1000;
	loadClear();
}

static int loadFail(void)
{
	if (L.kind == LOAD_PAGE) { C3D_TexDelete(&g.page[L.idx]); g.pageState[L.idx] = 2; }
	if (L.kind == LOAD_BG) g.bgId[L.idx] = -2 - L.id;
	broken(L.name);
	loadClear();
	return -1;
}

static int loadDone(void)
{
	if (L.kind == LOAD_PAGE) {
		if (~L.crc != L.want) return loadFail();
		C3D_Tex *t = &g.page[L.idx];
		C3D_TexFlush(t);
		C3D_TexSetFilter(t, GPU_LINEAR, GPU_LINEAR);
		C3D_TexSetWrap(t, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
		g.pageState[L.idx] = 1;
	} else {
		C3D_TexFlush(&g.bg[L.idx]);
		g.bgSub[L.idx] = (Tex3DS_SubTexture){(u16)L.w, (u16)L.h, 0.0f, 1.0f, (float)L.w / BG_TEX_W,
		                                    1.0f - (float)L.h / BG_TEX_H};
		g.bgId[L.idx] = L.id;
	}
	loadClear();
	return 1;
}

/* Read slices until the file is in (1), it failed (-1) or the frame's time is spent (0). At least one slice per call. */
static int loadRun(bool sync)
{
	for (;;) {
		const u32 n = L.total - L.done < LOAD_CHUNK ? L.total - L.done : LOAD_CHUNK;
		if (n && fread(L.dst + L.done, 1, n, L.f) != n) return loadFail();
		if (msrHostReadDelay) msrHostReadDelay(n);
		if (L.kind == LOAD_PAGE) L.crc = crcUpdate(L.crc, L.dst + L.done, n);
		L.done += n;
		if (L.done >= L.total) return loadDone();
		if (!sync && feNow() >= g_deadline) return 0;
	}
}

/* TEXF as tools/fe_art_pack.py writes it: PICA formats 2 RGBA4, 3 RGB565, 4 RGB5A1. 1 ready, 0 reading, -1 unusable. */
static int pageStep(int page, bool sync)
{
	if (page < 0 || page >= FE_PAGES_TEX) return -1;
	if (g.pageState[page] == 1) return 1;
	if (g.pageState[page] == 2) return -1;
	if (L.kind != LOAD_NONE && !(L.kind == LOAD_PAGE && L.idx == page)) {
		if (!sync) return 0;       /* one file at a time: the other is first in line */
		loadCancel();
	}
	if (L.kind == LOAD_NONE) {
		if (!sync && feNow() >= g_deadline) return 0;
		char path[192];
		snprintf(L.name, sizeof L.name, "fe_page%02d.texf", page);
		snprintf(path, sizeof path, "%sfe/%s", g.root, L.name);
		L.kind = LOAD_PAGE; L.idx = page;
		L.f = fopen(path, "rb");
		TexfHdr h;
		bool ok = L.f && fread(&h, sizeof h, 1, L.f) == 1 && !memcmp(h.magic, "TEXF", 4) && h.version == 1 &&
		          h.picafmt >= 2 && h.picafmt <= 4 && h.bpp == 2 && h.tiling == 1 && h.w >= 8 && h.w <= 1024 &&
		          h.h >= 8 && h.h <= 1024 && !(h.w & (h.w - 1)) && !(h.h & (h.h - 1)) && h.length == (u32)h.w * h.h * 2;
		if (ok) ok = C3D_TexInit(&g.page[page], h.w, h.h, h.picafmt == 2 ? GPU_RGBA4 : h.picafmt == 3 ? GPU_RGB565 : GPU_RGBA5551);
		if (!ok) { g.pageState[page] = 2; broken(L.name); loadClear(); return -1; }
		g.pageState[page] = 3;
		L.dst = g.page[page].data; L.total = h.length; L.want = h.crc; L.crc = 0xffffffffu;
	}
	return loadRun(sync);
}

/* One backdrop per screen (.msbg, tools/frontend_bg_pack.py). */
static int bgStep(int screen, int id, bool sync)
{
	if (g.bgId[screen] == id) return 1;
	if (g.bgId[screen] == -2 - id) return -1;
	if (L.kind != LOAD_NONE && !(L.kind == LOAD_BG && L.idx == screen && L.id == id)) {
		if (!(L.kind == LOAD_BG && L.idx == screen) && !sync) return 0;   /* another file is first in line */
		loadCancel();   /* the same screen wants another backdrop now, or a blocking read takes over */
	}
	if (L.kind == LOAD_NONE) {
		if (!sync && feNow() >= g_deadline) return 0;
		char path[192];
		snprintf(L.name, sizeof L.name, "bg/%.24s.%c.msbg", g.pack.backdrop[id], screen == FE_TOP ? 't' : 'b');
		snprintf(path, sizeof path, "%sfe/%s", g.root, L.name);
		L.kind = LOAD_BG; L.idx = screen; L.id = id;
		g.bgId[screen] = -1000;   /* the texture is being overwritten: it holds nothing valid until the file is in */
		L.f = fopen(path, "rb");
		unsigned char hdr[12] = {0};
		bool ok = L.f && fread(hdr, 1, sizeof hdr, L.f) == sizeof hdr && !memcmp(hdr, "MSBG", 4);
		L.w = hdr[4] | hdr[5] << 8; L.h = hdr[6] | hdr[7] << 8;
		ok = ok && (hdr[8] | hdr[9] << 8) == BG_TEX_W && (hdr[10] | hdr[11] << 8) == BG_TEX_H && L.w && L.w <= BG_TEX_W &&
		     L.h && L.h <= BG_TEX_H;
		if (ok && !g.bgInit[screen]) {
			g.bgInit[screen] = C3D_TexInit(&g.bg[screen], BG_TEX_W, BG_TEX_H, GPU_RGB565);
			if (g.bgInit[screen]) {
				C3D_TexSetFilter(&g.bg[screen], GPU_LINEAR, GPU_LINEAR);
				C3D_TexSetWrap(&g.bg[screen], GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
			}
		}
		if (!ok || !g.bgInit[screen]) { g.bgId[screen] = -2 - id; broken(L.name); loadClear(); return -1; }
		L.dst = g.bg[screen].data; L.total = BG_TEX_W * BG_TEX_H * 2;
	}
	return loadRun(sync);
}

/* Blocking forms, for a draw that asks for something the dry pass did not name. */
static bool pageTexture(int page) { return pageStep(page, true) == 1; }
static bool backdropTexture(int screen, int id) { return bgStep(screen, id, true) == 1; }

/* D28: the zone in force (the profile's), else the pack manifest's for boots without a profile. */
static int32_t homeZone(void)
{
	int gmt;
	return evbHomeGmtOverride(&gmt) ? gmt : g.homeGmt;
}

static int manifestHomeGmt(const char *root)
{
	char path[192], line[160];
	snprintf(path, sizeof path, "%smanifest.txt", root);
	FILE *f = fopen(path, "r");
	int gmt = 0;
	if (!f) return 0;
	while (fgets(line, sizeof line, f))
		if (sscanf(line, "scene_home_gmt=%d", &gmt) == 1) break;
	fclose(f);
	return gmt >= -12 && gmt <= 14 ? gmt : 0;
}

/* Header and size of a file the pages will need; the content is checked when it is loaded. */
static bool fileLooksRight(const char *name, const char *magic, size_t size)
{
	char path[192], head[4];
	snprintf(path, sizeof path, "%sfe/%s", g.root, name);
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	bool ok = fread(head, 1, 4, f) == 4 && !memcmp(head, magic, 4) && !fseek(f, 0, SEEK_END);
	const long n = ok ? ftell(f) : -1;
	fclose(f);
	return ok && (size ? n == (long)size : n > (long)sizeof(TexfHdr));
}

static void needSprite(uint8_t *need, int id)
{
	if (id >= 0 && id < FE_SPRITES && g.pack.sprites[id].w && g.pack.sprites[id].page < FE_PAGES_TEX)
		need[g.pack.sprites[id].page] = 1;
}

/* Every texture page and backdrop the packed pages draw from. NULL, or the first one unusable. */
static const char *missingFile(void)
{
	static char why[96];
	char name[64];
	uint8_t need[FE_PAGES_TEX] = {0};
	for (int i = 0; i < FE_FONTS; i++)
		for (int c = 32; c < 127; c++) {
			const int glyph = g.pack.fonts[i].map[c] & 127;
			if (g.pack.fonts[i].width[glyph] && g.pack.fonts[i].page[glyph] < FE_PAGES_TEX)
				need[g.pack.fonts[i].page[glyph]] = 1;
		}
	needSprite(need, g.pack.global.dialSprite);
	for (int i = 0; i < g.pack.pageCount; i++) {
		const FePage *page = &g.pack.pages[i];
		for (int k = 0; k < page->opCount; k++)
			if (page->ops[k].type == FE_OP_SPRITE) needSprite(need, page->ops[k].id);
		for (int k = 0; k < page->hintCount; k++) needSprite(need, page->hints[k].sprite);
		if (page->backdrop < 0 || page->backdrop >= FE_BACKDROPS) continue;
		for (int screen = 0; screen < 2; screen++) {
			snprintf(name, sizeof name, "bg/%s.%c.msbg", g.pack.backdrop[page->backdrop], screen ? 'b' : 't');
			if (!fileLooksRight(name, "MSBG", 12 + BG_TEX_W * BG_TEX_H * 2)) goto missing;
		}
	}
	for (int i = 0; i < FE_PAGES_TEX; i++) {
		if (!need[i]) continue;
		snprintf(name, sizeof name, "fe_page%02d.texf", i);
		if (!fileLooksRight(name, "TEXF", 0)) goto missing;
	}
	return NULL;
missing:
	snprintf(why, sizeof why, "fe/%s is missing or damaged", name);
	return why;
}

bool menusFeOpen(const char *root)
{
	static char logged[96];
	if (g.open) return true;
	memset(&g, 0, sizeof g);
	memset(&L, 0, sizeof L);
	snprintf(g.root, sizeof g.root, "%s", root);
	g.bgId[0] = g.bgId[1] = -1000;
	/* fe/hold.txt in the pack keeps the port's menus up: the card build of 12 Dec 2026 carries it, because
	 * the original pages drew garbled text in the emulator. Delete the file to try them. */
	char holdPath[192];
	snprintf(holdPath, sizeof holdPath, "%sfe/hold.txt", g.root);
	FILE *holdFile = fopen(holdPath, "rb");
	const bool hold = holdFile != NULL;
	if (holdFile) fclose(holdFile);
	size_t uiSize = 0, artSize = 0, fontSize = 0;
	u8 *ui = readFile("fe_ui.bin", 1u << 20, &uiSize);
	u8 *art = readFile("fe_art.txt", 64u << 10, &artSize);
	u8 *fonts = readFile("fe_fonts.bin", 16u << 10, &fontSize);
	const char *error = hold ? "held by fe/hold.txt"
	                  : !ui ? "no fe/fe_ui.bin in the pack (build one with tools/fe_pack.py)"
	                  : !art || !fonts ? "fe/fe_art.txt or fe/fe_fonts.bin is missing"
	                  : fePackParse(&g.pack, ui, uiSize, (const char *)art, artSize, fonts, fontSize);
	free(ui);
	free(art);
	free(fonts);
	if (!error) {
		error = g.pack.pageCount > FE_PAGES_MAX ? "too many pages in fe/fe_ui.bin" : missingFile();
		if (error) fePackFree(&g.pack);
	}
	if (!error) {
		g.text = C2D_TextBufNew(256);
		if (!g.text) { fePackFree(&g.pack); error = "out of memory"; }
	}
	if (error) {
		if (strcmp(logged, error)) diagLog("FRONTEND-ART off, port menus stay: %s", error);
		snprintf(logged, sizeof logged, "%s", error);
		return false;
	}
	g.homeGmt = manifestHomeGmt(root);
	g.rand = 1;
	g.open = true;
	diagLog("FRONTEND-ART original pages on: pages=%d home_gmt=%d", g.pack.pageCount, (int)g.homeGmt);
	return true;
}

void menusFeClose(void)
{
	if (!g.open) return;
	loadCancel();   /* a page still being read */
	for (int i = 0; i < FE_PAGES_TEX; i++) if (g.pageState[i] == 1) C3D_TexDelete(&g.page[i]);
	for (int i = 0; i < 2; i++) if (g.bgInit[i]) C3D_TexDelete(&g.bg[i]);
	C2D_TextBufDelete(g.text);
	fePackFree(&g.pack);
	memset(&g, 0, sizeof g);
	diagLog("FRONTEND-ART freed");
}

/* ---- input ---- */
unsigned menusFeButtons(const MenusFlow *flow, unsigned pressed)
{
	const MenusFeScreen *s = g.open ? screenFor(flow) : NULL;
	if (s && s->fixed) return pressed & ~(unsigned)(MENUS_BTN_LEFT | MENUS_BTN_RIGHT | MENUS_BTN_UP | MENUS_BTN_DOWN);
	if (!s || !s->sideways) return pressed;
	unsigned out = pressed & ~(unsigned)(MENUS_BTN_LEFT | MENUS_BTN_RIGHT | MENUS_BTN_UP | MENUS_BTN_DOWN);
	if (pressed & MENUS_BTN_LEFT) out |= MENUS_BTN_UP;
	if (pressed & MENUS_BTN_RIGHT) out |= MENUS_BTN_DOWN;
	return out;
}

MenusAction menusFeTouch(MenusFlow *flow, int x, int y)
{
	const MenusFeScreen *s = g.open ? screenFor(flow) : NULL;
	const FePage *page = s ? fePackPage(&g.pack, s->page) : NULL;
	if (!page) return MENUS_ACT_NONE;
	if (s->fixed) return menusFlowStep(flow, MENUS_BTN_A);        /* no drawn button: a tap anywhere is A */
	if (!page->buttonCount) return menusFlowStep(flow, MENUS_BTN_START);
	const int button = feTouchButton(page, x, y);
	if (button < 0) return MENUS_ACT_NONE;
	const int item = s->item ? s->item(flow, button) : button;
	if (item == flow->cursor) return menusFlowStep(flow, MENUS_BTN_A);
	menusFlowFocusItem(flow, item);
	if (s->tapPresses && flow->cursor == item) return menusFlowStep(flow, MENUS_BTN_A);
	return MENUS_ACT_NONE;
}

/* ---- drawing ---- */
static u32 color32(uint32_t rgba)
{
	return C2D_Color32(rgba >> 24, (rgba >> 16) & 255, (rgba >> 8) & 255, rgba & 255);
}

static void gBackdrop(void *ctx, int screen, int id, uint32_t rgba)
{
	(void)ctx;
	if (id < 0 || id >= FE_BACKDROPS || !backdropTexture(screen, id)) return;
	C2D_Image image = {&g.bg[screen], &g.bgSub[screen]};
	C2D_ImageTint tint;
	C2D_PlainImageTint(&tint, color32(rgba), 1.0f);
	if (C2D_DrawImageAt(image, 0, 0, 0.5f, &tint, 1.0f, 1.0f)) g.drawn.bg++;
}

static void gRect(void *ctx, int screen, float x, float y, float w, float h, uint32_t rgba)
{
	(void)ctx; (void)screen;
	if (C2D_DrawRectSolid(x, y, 0.5f, w, h, color32(rgba))) g.drawn.rect++;
}

static void gQuad(void *ctx, int screen, const float xy[8], uint32_t rgba)
{
	(void)ctx; (void)screen;
	const u32 c = color32(rgba);
	const bool a = C2D_DrawTriangle(xy[0], xy[1], c, xy[2], xy[3], c, xy[4], xy[5], c, 0.5f);
	const bool b = C2D_DrawTriangle(xy[0], xy[1], c, xy[4], xy[5], c, xy[6], xy[7], c, 0.5f);
	if (a && b) g.drawn.quad++;
}

static void gImage(void *ctx, int screen, int page, int sx, int sy, int sw, int sh, float x, float y, float w,
                   float h, uint32_t rgba)
{
	(void)ctx; (void)screen;
	if (!pageTexture(page)) return;
	C3D_Tex *t = &g.page[page];
	Tex3DS_SubTexture sub = {(u16)sw, (u16)sh, (float)sx / t->width, 1.0f - (float)sy / t->height,
	                         (float)(sx + sw) / t->width, 1.0f - (float)(sy + sh) / t->height};
	C2D_Image image = {t, &sub};
	C2D_ImageTint tint;
	C2D_PlainImageTint(&tint, color32(rgba), 1.0f);
	const C2D_DrawParams params = {{x, y, w, h}, {0.0f, 0.0f}, 0.5f, 0.0f};
	if (C2D_DrawImage(image, &params, &tint)) g.drawn.image++;
}

static void gText(void *ctx, int screen, float x, float y, const char *s)
{
	(void)ctx;
#ifdef MSR_HOST_SCREEN_TEXT
	msrHostScreenText(screen == FE_BOTTOM, x, y, s);   /* the Mac harness's screen transcript */
#else
	(void)screen; (void)x; (void)y; (void)s;
#endif
}

static CityDate consoleDate(void)
{
	const time_t now = time(NULL);
	struct tm date;
	if (now == (time_t)-1 || !gmtime_r(&now, &date)) return (CityDate){0};
	return (CityDate){date.tm_hour, date.tm_min, date.tm_sec, date.tm_mday, date.tm_mon + 1, date.tm_year + 1900};
}

/* The dry pass: what the frame will ask for, last backdrop per screen (it covers the earlier ones) and each page. */
static struct { int bg[2]; u64 pages; } want;

static void gBackdropDry(void *ctx, int screen, int id, uint32_t rgba)
{
	(void)ctx; (void)rgba;
	if (id >= 0 && id < FE_BACKDROPS) want.bg[screen] = id;
}
static void gRectDry(void *ctx, int screen, float x, float y, float w, float h, uint32_t rgba)
{ (void)ctx; (void)screen; (void)x; (void)y; (void)w; (void)h; (void)rgba; }
static void gQuadDry(void *ctx, int screen, const float xy[8], uint32_t rgba)
{ (void)ctx; (void)screen; (void)xy; (void)rgba; }
static void gImageDry(void *ctx, int screen, int page, int sx, int sy, int sw, int sh, float x, float y, float w,
                      float h, uint32_t rgba)
{
	(void)ctx; (void)screen; (void)sx; (void)sy; (void)sw; (void)sh; (void)x; (void)y; (void)w; (void)h; (void)rgba;
	if (page >= 0 && page < FE_PAGES_TEX) want.pages |= 1ull << page;
}
static void gTextDry(void *ctx, int screen, float x, float y, const char *s)
{ (void)ctx; (void)screen; (void)x; (void)y; (void)s; }

/* All of it in (or unusable: that is the port's menus taking over, as before)? Reads on, within the frame's budget. */
static bool artReady(void)
{
	if (L.kind == LOAD_PAGE && !(want.pages >> L.idx & 1)) loadCancel();      /* no longer wanted */
	if (L.kind == LOAD_BG && want.bg[L.idx] < 0) loadCancel();
	/* A step that returns -1 has failed (loadFail: g.broken is set and the port's menus take over next frame): nothing
	 * more is opened and the frame draws nothing (E125 Q4b: it used to count as ready, drew one broken frame and left
	 * the next asset's file open). */
	if (g.broken) { loadCancel(); return false; }
	bool ready = true;
	for (int screen = 0; screen < 2; screen++) {
		if (want.bg[screen] < 0) continue;
		const int r = bgStep(screen, want.bg[screen], false);
		if (r < 0 || g.broken) { loadCancel(); return false; }
		if (r == 0) ready = false;
	}
	for (int page = 0; page < FE_PAGES_TEX; page++) {
		if (!(want.pages >> page & 1)) continue;
		const int r = pageStep(page, false);
		if (r < 0 || g.broken) { loadCancel(); return false; }
		if (r == 0) ready = false;
	}
	return ready;
}

/* A line of the port's own (system font on a dark bar, so it is not taken for the original's): at the
 * foot of the top screen, where no original button or touch box is. */
static void portLine(const char *line, float y, u32 color)
{
	C2D_Text t;
	if (!C2D_TextParse(&t, g.text, line)) return;
	C2D_TextOptimize(&t);
	C2D_DrawRectSolid(0, y, 0.5f, 400, 18, C2D_Color32(0, 0, 0, 200));
	C2D_DrawText(&t, C2D_WithColor | C2D_AlignCenter, 200, y + 2, 0.5f, 0.45f, 0.45f, color);
}

bool menusFeDraw(const MenusFlow *flow, C3D_RenderTarget *top, C3D_RenderTarget *bottom, const char *notice,
                 const char *status)
{
	const MenusFeScreen *s = g.open ? screenFor(flow) : NULL;
	const FePage *page = s ? fePackPage(&g.pack, s->page) : NULL;
	if (!page) return false;
	const bool entered = page != g.shown;
	/* what the frame will be; kept in g only once the page's art is in (see "art loading" above) */
	unsigned tick = entered ? 0 : g.tick + 1;
	bool clocks = g.clocks, bigClock = g.bigClock;
	if (entered) feFrameFlags(page, &clocks, &bigClock);
	memset(&g.drawn, 0, sizeof g.drawn);
	g_deadline = feNow() + loadBudgetTicks();

	FeFrame frame = {.page = page, .tick = tick, .clocks = clocks, .bigClock = bigClock,
	                 .hintMask = s->hints, .now = consoleDate(), .homeGmt = homeZone(), .rand = &g.rand};
	frame.focus = s->focus ? s->focus(flow) : flow->cursor;
	for (int i = 0; i < page->buttonCount && i < 32; i++)
		if (!s->enabled || s->enabled(flow, s->item ? s->item(flow, i) : i)) frame.enabled |= 1u << i;

	const FeGfx gfx = {NULL, gBackdrop, gRect, gQuad, gImage, gText};
	if (s->conds) frame.conds = s->conds(flow);
	if (s->values) s->values(flow, frame.value);
	/* a message box lies over its page, which is drawn settled, as it was left */
	const FePage *below = s->under ? fePackPage(&g.pack, s->under(flow)) : NULL;
	FeFrame under = frame;
	if (below) {
		under.page = below;
		under.tick = 1000;
		under.focus = -1;
		under.noHint = true;
		under.enabled = ~0u;
		frame.clocks = frame.bigClock = false;
		memset(under.value, 0, sizeof under.value);
		for (unsigned i = 0; i < sizeof g_screens / sizeof g_screens[0]; i++)
			if (g_screens[i] != s && !strcmp(g_screens[i]->page, below->name)) {
				static MenusFlow was;   /* 44 KB: off the stack (one thread draws) */
				was = *flow;
				was.cursor = flow->savedCursor[flow->confirmNo];
				if (g_screens[i]->conds) under.conds = g_screens[i]->conds(&was);
				if (g_screens[i]->values) g_screens[i]->values(flow, under.value);
				under.focus = g_screens[i]->focus ? g_screens[i]->focus(&was) : was.cursor;
				under.enabled = 0;
				for (int b = 0; b < below->buttonCount && b < 32; b++)
					if (!g_screens[i]->enabled || g_screens[i]->enabled(&was, g_screens[i]->item ? g_screens[i]->item(&was, b) : b))
						under.enabled |= 1u << b;
				break;
			}
	}
	/* Dry pass: name the art this frame needs and read some of it. Not ready: draw nothing, so the screens keep
	 * the last page. (The dry pass must not move the page's random numbers.) */
	{
		const FeGfx dry = {NULL, gBackdropDry, gRectDry, gQuadDry, gImageDry, gTextDry};
		const uint32_t savedRand = g.rand;
		want.bg[0] = want.bg[1] = -1;
		want.pages = 0;
		for (int screen = FE_TOP; screen <= FE_BOTTOM; screen++) {
			if (!(screen == FE_TOP ? top : bottom)) continue;
			if (below) feDrawPage(&g.pack, &under, &dry, screen);
			feDrawPage(&g.pack, &frame, &dry, screen);
		}
		g.rand = savedRand;
		if (!artReady()) {
			if (g.broken && !g.brokenLogged) {
				g.brokenLogged = true;
				diagLog("FRONTEND-ART frame not drawn: an asset of the page is unusable, the port's menus take over");
			}
			if (!g.held) g.heldSince = feNow();
			g.held++;
			return false;
		}
	}
	/* Only a frame that draws changes the draw state (E125 Q1: it used to be set before the art check and the early
	 * return left C2D_TintMult on for whatever drew next). */
	C2D_Prepare();
	C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA,
	               GPU_ONE_MINUS_SRC_ALPHA);
	C3D_AlphaTest(false, GPU_ALWAYS, 0);
	C2D_SetTintMode(C2D_TintMult);   /* texel x vertex colour, as the original draws */
	g.shown = page;
	g.tick = tick;
	g.clocks = clocks;
	g.bigClock = bigClock;
	if (entered) {
		g.visits[page - g.pack.pages]++;
		if (g.held) diagLog("FRONTEND-ART held page=%s frames=%u ms=%.0f", page->name, g.held,
		                    (double)(feNow() - g.heldSince) * 1000.0 / SYSCLOCK_ARM11);
	}
	g.held = 0;
	for (int screen = FE_TOP; screen <= FE_BOTTOM; screen++) {
		C3D_RenderTarget *target = screen == FE_TOP ? top : bottom;
		if (!target) continue;
		C2D_TargetClear(target, C2D_Color32(0, 0, 0, 255));
		C2D_SceneBegin(target);
		if (below) feDrawPage(&g.pack, &under, &gfx, screen);
		feDrawPage(&g.pack, &frame, &gfx, screen);
		if (screen == FE_TOP) {
			C2D_TextBufClear(g.text);
			const bool hasStatus = status && *status;
			if (hasStatus) portLine(status, 222, C2D_Color32(0xc0, 0xc0, 0xc0, 0xff));
			if (notice && *notice) portLine(notice, hasStatus ? 204 : 222, C2D_Color32(0xff, 0xd0, 0x40, 0xff));
		}
	}
	C2D_SetTintMode(C2D_TintSolid);
	/* What citro2d took of the first frame and of the first after PRESS START's delay: the host
	 * checks read this, so that a page that draws nothing does not pass. */
	if (entered || g.tick == 61)
		diagLog("FRONTEND-ART page %s visit=%u tick=%u bg=%u img=%u rect=%u quad=%u", page->name,
		        g.visits[page - g.pack.pages], g.tick, g.drawn.bg, g.drawn.image, g.drawn.rect, g.drawn.quad);
	return true;
}
#endif
