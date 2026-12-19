/* dash_3ds.c: see dash_3ds.h. Port UI drawn with citro2d (devkitPro libcitro2d) and the system font. */
#ifdef __3DS__
#include "dash_3ds.h"
#include "dash_target.h"
#include "attract_overlay.h"
#include "hud_top3ds.h"
#include "camera_3ds.h"
#include "idle_shader.h"
#include "diag.h"
#include "audio_codec.h"
#include "audio_player.h"

#include <citro2d.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef MSR_HOST_SCREEN_TEXT
#include <unistd.h>
#endif

#define BOTTOM_TRANSFER_FLAGS \
	(GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) | \
	GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB565) | \
	GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO))

#define MAP_MAX 512
#define MAP_WIDTH 162
#define MAP_HEIGHT 176
#define MAP_TEXTURE_SIDE 256
_Static_assert(MAP_WIDTH <= MAP_TEXTURE_SIDE && MAP_HEIGHT <= MAP_TEXTURE_SIDE,
               "map texture must cover the dashboard panel");

static bool g_open;
static C3D_RenderTarget *g_bottom;
static C3D_RenderTarget *g_top;
static C2D_TextBuf g_text;
static C2D_TextBuf g_labelText, g_menuText;

/* The four clock rows and either six finishing positions or four laps.
 * The key owns all values, including the order as well as its length. */
typedef struct {
	int32_t ms[4], row[6];
	char name[6][DASH_RIVAL_NAME];
	unsigned cars, laps, firstLap;
} TimingValues;
static struct {
	C2D_TextBuf buffer;
	C2D_Text line[10];
	float rowScale[6];
	TimingValues values;
	bool ready;
} g_timing;
static bool g_menuTextValid;
static MenusViewLines g_menuLines;
static DashMenuLayout g_menuLayout;
typedef struct {
	C2D_Text label, badge;
	bool split, locked, available;
} MenuCaption;
static MenuCaption g_menuRows[DASH_MENU_MAX];
static float g_mapXY[MAP_MAX * 2];
static unsigned g_mapCount;
static DashMap g_map;
static C3D_Tex g_mapTexture;
static C3D_RenderTarget *g_mapTarget;
static bool g_mapPending, g_mapReady, g_mapZoom;
static unsigned g_mapCachedFrames, g_mapLineFrames;
static int g_hudSkipped = -2;     /* mode last reported as not covered by the original HUD */

static const DashRect MAP_BOX = {4, 24, MAP_WIDTH, MAP_HEIGHT};
static const Tex3DS_SubTexture MAP_IMAGE = {
	.width = MAP_WIDTH, .height = MAP_HEIGHT,
	.left = 0.0f, .top = 1.0f, .right = MAP_WIDTH / (float)MAP_TEXTURE_SIDE,
	.bottom = 1.0f - MAP_HEIGHT / (float)MAP_TEXTURE_SIDE,
};

typedef enum {
	LABEL_NO_MAP, LABEL_ZOOM_IN, LABEL_ZOOM_OUT, LABEL_DEBUG, LABEL_KMH, LABEL_MPH, LABEL_MANUAL_CAPS, LABEL_AUTO_CAPS,
	LABEL_PAUSE, LABEL_RESTART, LABEL_CAM_CHASE, LABEL_CAM_HIGH, LABEL_MANUAL, LABEL_AUTO, LABEL_GEARBOX, LABEL_SHIFT_KEYS, LABEL_HANDBRAKE, LABEL_MUTED, LABEL_SOUND_ON,
	LABEL_SOUND_OFF, LABEL_REVERSE_KEY, LABEL_METROPOLIS, LABEL_STREET_RACER,
	LABEL_TIMING, LABEL_LIVE, LABEL_STANDINGS, LABEL_LAPS, LABEL_NO_LAPS, LABEL_INPUTS, LABEL_BACK, LABEL_STEER,
	LABEL_GAS, LABEL_BRAKE, LABEL_REC, LABEL_NO_LOG, LABEL_MARK, LABEL_MARKED, LABEL_FAST, LABEL_STEADY, LABEL_LATE,
	LABEL_NIGHT, LABEL_NIGHT_HIGH, LABEL_ORIGINAL, LABEL_CAM_BUMPER, LABEL_CAM_IN_CAR, LABEL_CAM_CHASE_VIEW,
	LABEL_COUNT
} DashLabel;

static const char *const LABEL_TEXT[LABEL_COUNT] = {
	[LABEL_NO_MAP] = "NO ROUTE MAP", [LABEL_DEBUG] = "...",
	[LABEL_ZOOM_IN] = "Zoom in", [LABEL_ZOOM_OUT] = "Full map",
	[LABEL_KMH] = "KM/H", [LABEL_MPH] = "MPH",
	[LABEL_MANUAL_CAPS] = "MANUAL", [LABEL_AUTO_CAPS] = "AUTO",
	[LABEL_PAUSE] = "Pause", [LABEL_RESTART] = "Restart",
	[LABEL_CAM_CHASE] = "Cam Behind", [LABEL_CAM_HIGH] = "Cam Hover",
	[LABEL_MANUAL] = "Manual", [LABEL_AUTO] = "Auto",
	[LABEL_GEARBOX] = "Gearbox", [LABEL_SHIFT_KEYS] = "L- / R+",
	[LABEL_HANDBRAKE] = "Handbrake",
	[LABEL_REVERSE_KEY] = "Hold L for R",
	[LABEL_MUTED] = "Muted", [LABEL_SOUND_ON] = "Sound On", [LABEL_SOUND_OFF] = "Sound Off",
	[LABEL_METROPOLIS] = "METROPOLIS", [LABEL_STREET_RACER] = "STREET RACER",
	[LABEL_TIMING] = "TIMING", [LABEL_LIVE] = "Live >", [LABEL_STANDINGS] = "STANDINGS", [LABEL_LAPS] = "LAPS",
	[LABEL_NO_LAPS] = "NO LAPS YET", [LABEL_INPUTS] = "INPUTS", [LABEL_BACK] = "Back >", [LABEL_STEER] = "Steer",
	[LABEL_GAS] = "Gas", [LABEL_BRAKE] = "Brake", [LABEL_REC] = "SD REC", [LABEL_NO_LOG] = "NO LOG",
	[LABEL_MARK] = "Mark", [LABEL_MARKED] = "Marked", [LABEL_FAST] = "17 ms", [LABEL_STEADY] = "33 ms",
	[LABEL_LATE] = "42+", [LABEL_NIGHT] = "Night +", [LABEL_NIGHT_HIGH] = "Night ++", [LABEL_ORIGINAL] = "Original",
	[LABEL_CAM_BUMPER] = "Cam Bumper", [LABEL_CAM_IN_CAR] = "Cam In-car", [LABEL_CAM_CHASE_VIEW] = "Cam Chase",
};
static C2D_Text g_labels[LABEL_COUNT];

static bool cacheText(C2D_Text *out, C2D_TextBuf buffer, const char *s)
{
	const char *end = C2D_TextParse(out, buffer, s);
	if (!end || *end) return false;
	C2D_TextOptimize(out);
	return true;
}

static C2D_TextBuf openLabelCache(void)
{
	size_t capacity = 1;
	for (unsigned i = 0; i < LABEL_COUNT; i++) capacity += strlen(LABEL_TEXT[i]);
	C2D_TextBuf buffer = C2D_TextBufNew(capacity);
	if (!buffer) return NULL;
	for (unsigned i = 0; i < LABEL_COUNT; i++) {
		if (!cacheText(&g_labels[i], buffer, LABEL_TEXT[i])) {
			C2D_TextBufDelete(buffer);
			return NULL;
		}
	}
	return buffer;
}

bool dash3dsReady(void) { return g_open; }

bool dash3dsOpen(void)
{
	if (g_open) return true;
	if (!idleShaderPrepare()) {
		diagLog("DASH open failed: idle shader");
		return false;
	}
	if (!C2D_Init(C2D_DEFAULT_MAX_OBJECTS)) {
		diagLog("DASH open failed: Citro2D initialization");
		return false;
	}
	g_text = C2D_TextBufNew(4096);
	g_bottom = C3D_RenderTargetCreate(240, 320, GPU_RB_RGBA8, -1);
	if (!g_text || !g_bottom) {
		diagLog("DASH open failed: text_buffer=%d bottom_target=%d", g_text != NULL, g_bottom != NULL);
		if (g_text) C2D_TextBufDelete(g_text);
		if (g_bottom) C3D_RenderTargetDelete(g_bottom);
		g_text = NULL; g_bottom = NULL;
		idleShaderBind();
		C2D_Fini();
		return false;
	}
	C3D_RenderTargetSetOutput(g_bottom, GFX_BOTTOM, GFX_LEFT, BOTTOM_TRANSFER_FLAGS);
	g_labelText = openLabelCache();
	g_timing.buffer = C2D_TextBufNew(10 * 32);
	g_menuText = C2D_TextBufNew(16 * MENUS_VIEW_COLS);
	g_menuTextValid = false;
	g_open = true;
	return true;
}

void dash3dsSetHudDir(const char *dir)
{
	hudTop3dsClose();
	g_hudSkipped = -2;
	if (!g_open || !dir || !*dir) return;
	if (hudTop3dsOpen(dir)) diagLog("HUD original top HUD on (pack files from %s)", dir);
	else diagLog("HUD original top HUD off: %s; using the port's lap clock", hudTop3dsError());
}

void dash3dsClose(void)
{
	dash3dsStopReader();
	if (!g_open) return;
	/* On HOME close VBlank callbacks may stay disabled. Target deletion still drains GX. */
	if (!aptShouldClose()) C3D_FrameSync();
	hudTop3dsClose();
	if (g_mapTarget) {
		C3D_RenderTargetDelete(g_mapTarget);
		C3D_TexDelete(&g_mapTexture);
		g_mapTarget = NULL;
	}
	C3D_RenderTargetDelete(g_bottom);
	if (g_labelText) C2D_TextBufDelete(g_labelText);
	if (g_timing.buffer) C2D_TextBufDelete(g_timing.buffer);
	memset(&g_timing, 0, sizeof g_timing);
	if (g_menuText) C2D_TextBufDelete(g_menuText);
	C2D_TextBufDelete(g_text);
	idleShaderBind();
	C2D_Fini();
	g_bottom = NULL; g_text = NULL; g_open = false;
	g_labelText = g_menuText = NULL;
	g_menuTextValid = false;
	g_mapCount = 0; g_map.valid = false;
	g_mapPending = g_mapReady = false;
}

void dash3dsInvalidateMap(void)
{
	g_mapReady = false;
	g_mapPending = g_map.valid && g_mapTarget;
}

void dash3dsMapTap(int x, int y)
{
	if (!g_mapReady || x < MAP_BOX.x || x >= MAP_BOX.x + MAP_BOX.w ||
	    y < MAP_BOX.y || y >= MAP_BOX.y + MAP_BOX.h) return;
	g_mapZoom = !g_mapZoom;
	diagLog("DASH MAP zoom=%d", g_mapZoom ? 2 : 1);
}

void dash3dsMapDrawCounts(unsigned *cached, unsigned *lines)
{
	*cached = g_mapCachedFrames;
	*lines = g_mapLineFrames;
}

void dash3dsSetMapScaled(const RoutePoint *points, unsigned count, bool scaleMap)
{
	g_mapCount = 0;
	g_mapZoom = false;
	g_map.valid = false;
	g_mapPending = g_mapReady = false;
	g_mapCachedFrames = g_mapLineFrames = 0;
	if (!points || count < 2) return;
	unsigned step = 1 + (count - 1) / MAP_MAX;
	for (unsigned i = 0; i < count && g_mapCount < MAP_MAX; i += step) {
		g_mapXY[g_mapCount * 2] = points[i].x;
		g_mapXY[g_mapCount * 2 + 1] = points[i].z;
		g_mapCount++;
	}
	if (!dashMapFitScaled(&g_map, g_mapXY, g_mapCount, 2, MAP_BOX, 6.0f, scaleMap)) return;
	for (unsigned i = 0; i < g_mapCount; i++) {
		float *point = &g_mapXY[i * 2];
		dashMapProject(&g_map, point[0], point[1], &point[0], &point[1]);
		if (!isfinite(point[0]) || !isfinite(point[1])) {
			g_map.valid = false;
			return;
		}
	}
	if (g_open && !g_mapTarget &&
	    C3D_TexInitVRAM(&g_mapTexture, MAP_TEXTURE_SIDE, MAP_TEXTURE_SIDE, GPU_RGBA8)) {
		C3D_TexSetFilter(&g_mapTexture, GPU_NEAREST, GPU_NEAREST);
		C3D_TexSetWrap(&g_mapTexture, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
		g_mapTarget = C3D_RenderTargetCreateFromTex(&g_mapTexture, GPU_TEXFACE_2D, 0, -1);
		if (!g_mapTarget) C3D_TexDelete(&g_mapTexture);
	}
	dash3dsInvalidateMap();
}

void dash3dsSetMap(const RoutePoint *points, unsigned count)
{
	dash3dsSetMapScaled(points, count, true);
}

/* ---- drawing helpers ---- */
#define COL_BG      C2D_Color32(0x10, 0x14, 0x1c, 0xff)
#define COL_PANEL   C2D_Color32(0x1e, 0x25, 0x33, 0xff)
#define COL_TEXT    C2D_Color32(0xf2, 0xf4, 0xf8, 0xff)
#define COL_DIM     C2D_Color32(0x9a, 0xa4, 0xb4, 0xff)
#define COL_ACCENT  C2D_Color32(0xff, 0xc4, 0x2e, 0xff)
#define COL_GOOD    C2D_Color32(0x4c, 0xd9, 0x64, 0xff)
#define COL_BAD     C2D_Color32(0xff, 0x5a, 0x4f, 0xff)
#define COL_ROAD    C2D_Color32(0x8c, 0x96, 0xa8, 0xff)
#define COL_OPP     C2D_Color32(0x4f, 0x9d, 0xff, 0xff)
#define COL_BTN     C2D_Color32(0x2c, 0x36, 0x4a, 0xff)
#define COL_BTN_ON  C2D_Color32(0x3d, 0x6b, 0x45, 0xff)
#define MENU_BG     C2D_Color32(0x09, 0x12, 0x1b, 0xff)
#define MENU_ROW    C2D_Color32(0x16, 0x27, 0x34, 0xff)
#define MENU_FOCUS  C2D_Color32(0x23, 0x3c, 0x49, 0xff)
#define MENU_LINE   C2D_Color32(0x34, 0x50, 0x5c, 0xff)


/* ---- original frontend backgrounds (tools/frontend_bg_pack.py .msbg files on the SD card) ---- */
#define BG_TEX_W 512
#define BG_TEX_H 256
typedef struct { C3D_Tex tex; Tex3DS_SubTexture sub; bool inited, valid; } BgSlot;
static BgSlot g_bg[2];             /* 0 = bottom 320x240, 1 = top 400x240 */
static char g_bgName[40];
static char g_pageTitle[48];
static float g_fade;                /* 1 -> 0 black fade-in after a screen change */

/* The files of the pages a race can open, read at the race load and held on the heap, so that opening one inside a race
 * reads nothing from the card (queue P12; two files of 256 KB a page, no linear memory). They do not change in a run. */
#define BG_PIXEL_BYTES (BG_TEX_W * BG_TEX_H * 2u)
/* The reader thread checks for cancel between reads of this size; a page change joins it, so one chunk is the longest a
 * page change can wait on the card (16 KB: about 11 ms at the 1.5 MB/s the host injects, 6 ms at the console's measured rate). */
#define BG_WORKER_CHUNK 16384u
#define BG_FILE_BYTES (12u + BG_PIXEL_BYTES)
#define BG_HELD 6
static struct { char path[160]; unsigned char *bytes; } g_held[BG_HELD];

static const unsigned char *bgHeld(const char *path)
{
	for (unsigned i = 0; i < BG_HELD; i++)
		if (g_held[i].bytes && !strcmp(g_held[i].path, path)) return g_held[i].bytes;
	return NULL;
}

static void bgHold(const char *path)
{
	unsigned i = 0;
	while (i < BG_HELD && g_held[i].bytes) i++;
	if (i == BG_HELD || bgHeld(path)) return;
	FILE *f = fopen(path, "rb");
	if (!f) return;
	unsigned char *bytes = malloc(BG_FILE_BYTES);
	if (bytes && fread(bytes, 1, BG_FILE_BYTES, f) == BG_FILE_BYTES) {
		snprintf(g_held[i].path, sizeof g_held[i].path, "%s", path);
		g_held[i].bytes = bytes;
	} else free(bytes);
	fclose(f);
}

/* Where a page change's backdrop time goes (the menus' PAGEHITCH line): the card read and the texture flush. */
extern u64 msrHostWallTick(void) __attribute__((weak));
extern void msrHostReadDelay(size_t bytes) __attribute__((weak));   /* host only: an injected slow card */
static u64 bgNow(void) { return msrHostWallTick ? msrHostWallTick() : svcGetSystemTick(); }
static u64 g_bgReadTicks, g_bgFlushTicks;

void dash3dsBackgroundTimes(float *readMs, float *flushMs)
{
	*readMs = (float)(g_bgReadTicks * 1000.0 / SYSCLOCK_ARM11);
	*flushMs = (float)(g_bgFlushTicks * 1000.0 / SYSCLOCK_ARM11);
	g_bgReadTicks = g_bgFlushTicks = 0;
}

static bool bgLoad(BgSlot *slot, const char *path)
{
	const u64 t0 = bgNow();
	slot->valid = false;
	const unsigned char *held = bgHeld(path);
	FILE *f = held ? NULL : fopen(path, "rb");
	if (!held && !f) return false;
	unsigned char hdr[12] = {0};
	if (held) memcpy(hdr, held, sizeof hdr);
	bool ok = (held || fread(hdr, 1, sizeof hdr, f) == sizeof hdr) && !memcmp(hdr, "MSBG", 4);
	unsigned w = hdr[4] | (hdr[5] << 8), h = hdr[6] | (hdr[7] << 8);
	ok = ok && (hdr[8] | (hdr[9] << 8)) == BG_TEX_W && (hdr[10] | (hdr[11] << 8)) == BG_TEX_H && w && w <= BG_TEX_W && h && h <= BG_TEX_H;
	if (ok && !slot->inited) {
		slot->inited = C3D_TexInit(&slot->tex, BG_TEX_W, BG_TEX_H, GPU_RGB565);
		if (slot->inited) {
			C3D_TexSetFilter(&slot->tex, GPU_LINEAR, GPU_LINEAR);
			C3D_TexSetWrap(&slot->tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
		}
	}
	ok = ok && slot->inited;
	if (ok && held) memcpy(slot->tex.data, held + sizeof hdr, BG_PIXEL_BYTES);
	else if (ok) { ok = fread(slot->tex.data, 1, BG_PIXEL_BYTES, f) == BG_PIXEL_BYTES; if (msrHostReadDelay) msrHostReadDelay(BG_PIXEL_BYTES); }
	if (f) fclose(f);
	const u64 t1 = bgNow();
	g_bgReadTicks += t1 - t0;
	if (!ok) return false;
	C3D_TexFlush(&slot->tex);
	g_bgFlushTicks += bgNow() - t1;
	slot->sub = (Tex3DS_SubTexture){(u16)w, (u16)h, 0.0f, 1.0f, (float)w / BG_TEX_W, 1.0f - (float)h / BG_TEX_H};
	slot->valid = true;
	return true;
}

void dash3dsSetPageTitle(const char *title) { snprintf(g_pageTitle, sizeof g_pageTitle, "%s", title ? title : ""); }

static void stageAbandonIfOn(void);

void dash3dsSetBackground(const char *root, const char *pic)
{
	if (!g_open) return;
	if (!pic || !*pic) { g_bgName[0] = '\0'; g_bg[0].valid = g_bg[1].valid = false; return; }
	if (!strcmp(pic, g_bgName)) return;
	stageAbandonIfOn();
	g_fade = 1.0f;
	snprintf(g_bgName, sizeof g_bgName, "%s", pic);   /* remember the attempt so a missing file is not retried each frame */
	char path[160];
	snprintf(path, sizeof path, "%sbg/%s.b.msbg", root, pic);
	bgLoad(&g_bg[0], path);
	snprintf(path, sizeof path, "%sbg/%s.t.msbg", root, pic);
	bgLoad(&g_bg[1], path);
}

/* The backdrop of a page change, read a slice at a time. The old backdrop pair is overwritten as the new files come in,
 * which is invisible because the caller draws nothing while this returns false (the screens keep the last frame). The
 * texture is written in place: no second pair, no staging buffer, 0 KiB more memory. */
#define BG_SLICE 16384u

static bool bgSlotInit(BgSlot *slot)
{
	if (!slot->inited) {
		slot->inited = C3D_TexInit(&slot->tex, BG_TEX_W, BG_TEX_H, GPU_RGB565);
		if (slot->inited) {
			C3D_TexSetFilter(&slot->tex, GPU_LINEAR, GPU_LINEAR);
			C3D_TexSetWrap(&slot->tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
		}
	}
	return slot->inited;
}

/* The read itself on a thread of its own, at the card's full speed, while the menu frames go on (they draw nothing yet and
 * take under 2 ms): the page appears one frame after the last byte, not many frames later. The worker writes the
 * textures in place, so it costs a 16 KiB stack for the length of the read and no pixel memory. */
static struct {
	Thread th;
	volatile int state;   /* 0 none, 1 reading, 2 finished */
	volatile int cancel;
	char path[2][160];
	bool ok[2];
	unsigned w[2], h[2];
} g_wk;

static void bgWorker(void *arg)
{
	(void)arg;
	for (int s = 0; s < 2 && !__atomic_load_n(&g_wk.cancel, __ATOMIC_ACQUIRE); s++) {
		g_wk.ok[s] = false;
		if (!g_bg[s].inited) continue;   /* no file when the main thread checked for the first allocation */
		FILE *f = fopen(g_wk.path[s], "rb");
		if (!f) continue;
		unsigned char hdr[12] = {0};
		bool ok = fread(hdr, 1, sizeof hdr, f) == sizeof hdr && !memcmp(hdr, "MSBG", 4);
		const unsigned w = hdr[4] | (hdr[5] << 8), h = hdr[6] | (hdr[7] << 8);
		ok = ok && (hdr[8] | (hdr[9] << 8)) == BG_TEX_W && (hdr[10] | (hdr[11] << 8)) == BG_TEX_H && w && w <= BG_TEX_W &&
		     h && h <= BG_TEX_H;
		unsigned done = 0;
		while (ok && done < BG_PIXEL_BYTES && !__atomic_load_n(&g_wk.cancel, __ATOMIC_ACQUIRE)) {
			const unsigned n = BG_PIXEL_BYTES - done < BG_WORKER_CHUNK ? BG_PIXEL_BYTES - done : BG_WORKER_CHUNK;
			ok = fread((unsigned char *)g_bg[s].tex.data + done, 1, n, f) == n;
			if (msrHostReadDelay) msrHostReadDelay(n);
			done += n;
		}
		fclose(f);
		g_wk.ok[s] = ok && done >= BG_PIXEL_BYTES;
		g_wk.w[s] = w;
		g_wk.h[s] = h;
	}
	__atomic_store_n(&g_wk.state, 2, __ATOMIC_RELEASE);
}

static void workerStop(void)
{
	if (!g_wk.th) return;
	__atomic_store_n(&g_wk.cancel, 1, __ATOMIC_RELEASE);
	threadJoin(g_wk.th, U64_MAX);
	threadFree(g_wk.th);
	g_wk.th = NULL;
	g_wk.state = 0;
	__atomic_store_n(&g_wk.cancel, 0, __ATOMIC_RELAXED);
}

static struct {
	bool on;
	bool threaded;
	char name[40];
	int slot;            /* next slot to read: 0 bottom, 1 top */
	FILE *f;
	unsigned done, w, h;
	unsigned frames;
	u64 since;
} g_stage;

static void stageAbandon(void)
{
	if (g_stage.on) diagLog("BACKDROP abandoned pic=%s after %u frames (%s)", g_stage.name, g_stage.frames, g_stage.threaded ? "reader thread joined" : "sliced");
	workerStop();
	if (g_stage.f) fclose(g_stage.f);
	memset(&g_stage, 0, sizeof g_stage);
}

static void stageAbandonIfOn(void) { if (g_stage.on) stageAbandon(); }

/* A page change polls until the reader stops. Loading a race, closing the menus,
 * suspending, sleeping or exiting must join immediately before reusing memory. */
static void begin(C3D_RenderTarget *t, u32 clear);

void dash3dsStopReader(void) { stageAbandonIfOn(); }

void dash3dsPrepareBanner(const char *title)
{
	dash3dsStopReader();
	g_fade = 0.0f;
	dash3dsSetPageTitle(title);
}

void dash3dsDrawHold(void)
{
	if (!g_open) return;
	if (g_bottom) begin(g_bottom, MENU_BG);
	if (g_top) begin(g_top, MENU_BG);
}

static unsigned g_wkUnder0;   /* audio underruns when the read began: the console-only question is whether a second reader on the card starves T2's music stream */
static aptHookCookie g_wkHook;
static bool g_wkHooked;
static void wkHook(APT_HookType type, void *param)
{
	(void)param;
	if (type == APTHOOK_ONSUSPEND || type == APTHOOK_ONSLEEP || type == APTHOOK_ONEXIT) stageAbandonIfOn();
}

/* Same plan as the music reader (audio_codec.h): the main thread's priority; core 2 on a New 3DS, the default core on an
 * Old 3DS or when core 2 is refused.  It reads bytes and nothing else: every GPU / texture call stays on the main thread. */
static Thread wkCreate(void)
{
	static int newModel = -1;
	s32 prio = 0x30;
	if (newModel < 0) { bool n3 = false; newModel = R_SUCCEEDED(APT_CheckNew3DS(&n3)) && n3 ? 1 : 0; }
	if (R_FAILED(svcGetThreadPriority(&prio, CUR_THREAD_HANDLE))) prio = 0x30;
	AudioReaderPlan plan;
	audioReaderPlan((int)prio, newModel, &plan);
	Thread t = threadCreate(bgWorker, NULL, 16384, plan.priority, plan.core, false);
	if (!t && plan.core != AUDIO_READER_DEFAULT_CORE) {
		diagLog("BACKDROP reader thread: core %d refused, default core", plan.core);
		t = threadCreate(bgWorker, NULL, 16384, plan.priority, AUDIO_READER_DEFAULT_CORE, false);
	}
	if (!t) diagLog("BACKDROP reader thread: not created, sliced read in the frame loop");
	else if (!g_wkHooked) { aptHook(&g_wkHook, wkHook, NULL); g_wkHooked = true; }
	return t;
}

/* Keep the last presented frame while the reader owns the textures. */
static bool bgWaitForReader(void)
{
#ifdef MSR_HOST_SCREEN_TEXT
	usleep(16667);   /* Host frames have no real display sync. */
#endif
	return false;
}

bool dash3dsBackgroundReady(const char *root, const char *pic, unsigned budgetMs)
{
	if (!g_open) return true;
	if (!pic || !*pic || !strcmp(pic, g_bgName)) {
		if (g_stage.on) stageAbandon();
		dash3dsSetBackground(root, pic);
		return true;
	}
	char path[160];
	/* A page switch can leave the current frame on screen. Ask the reader to stop and
	 * keep polling instead of waiting for an SD read on the drawing thread. A quick
	 * return to the same picture must also discard the cancelled, partial pair. */
	if (g_stage.on && (strcmp(g_stage.name, pic) ||
	                   (g_stage.threaded && __atomic_load_n(&g_wk.cancel, __ATOMIC_ACQUIRE)))) {
		if (g_stage.threaded) {
			__atomic_store_n(&g_wk.cancel, 1, __ATOMIC_RELEASE);
			if (__atomic_load_n(&g_wk.state, __ATOMIC_ACQUIRE) != 2) return bgWaitForReader();
		}
		stageAbandon();
	}
	if (!g_stage.on) {
		/* files already held in memory cost a copy, not a card read */
		snprintf(path, sizeof path, "%sbg/%s.b.msbg", root, pic);
		const bool heldB = bgHeld(path) != NULL;
		snprintf(path, sizeof path, "%sbg/%s.t.msbg", root, pic);
		if (heldB && bgHeld(path)) { dash3dsSetBackground(root, pic); return true; }
		g_stage.on = true;
		snprintf(g_stage.name, sizeof g_stage.name, "%s", pic);
		g_stage.since = bgNow();
		g_bgName[0] = '\0';   /* the pair is being replaced: coming back to the old page must read it again */
		g_bg[0].valid = g_bg[1].valid = false;
		/* Probe only to decide whether to allocate a texture. Once it exists, let the worker open each new
		 * file once. Packs without art still keep the 512 KiB for the race. */
		bool threaded = false;
		{
			bool all = true;
			for (int k = 0; k < 2; k++) {
				if (g_bg[k].inited) { threaded = true; continue; }
				snprintf(path, sizeof path, "%sbg/%s.%c.msbg", root, pic, k ? 't' : 'b');
				FILE *probe = fopen(path, "rb");
				if (!probe) continue;
				fclose(probe);
				if (bgSlotInit(&g_bg[k])) threaded = true; else all = false;
			}
			if (!all) threaded = false;
		}
#ifdef MSR_HOST_SCREEN_TEXT
		{   /* host: a budget or MSR_FE_LOAD_THREAD=0 picks the sliced read, a huge budget the old all-at-once one */
			const char *b = getenv("MSR_FE_LOAD_BUDGET_MS"), *t = getenv("MSR_FE_LOAD_THREAD");
			if ((b && *b) || (t && *t == '0')) threaded = false;
		}
#endif
		if (threaded) {
			snprintf(g_wk.path[0], sizeof g_wk.path[0], "%sbg/%s.b.msbg", root, pic);
			snprintf(g_wk.path[1], sizeof g_wk.path[1], "%sbg/%s.t.msbg", root, pic);
			__atomic_store_n(&g_wk.cancel, 0, __ATOMIC_RELAXED);
			g_wk.state = 1;
			{ AudioPlayerStats st; audioPlayerStats(&st); g_wkUnder0 = st.underruns; }
			g_wk.th = wkCreate();
			if (!g_wk.th) g_wk.state = 0;   /* no thread: the sliced read below */
			g_stage.threaded = g_wk.th != NULL;
		}
	}
	if (g_stage.threaded) {
		g_stage.frames++;
		if (__atomic_load_n(&g_wk.state, __ATOMIC_ACQUIRE) != 2) return bgWaitForReader();
		threadJoin(g_wk.th, U64_MAX);
		threadFree(g_wk.th);
		g_wk.th = NULL;
		g_wk.state = 0;
		const u64 t1 = bgNow();
		for (int k = 0; k < 2; k++) {
			if (!g_wk.ok[k]) continue;
			C3D_TexFlush(&g_bg[k].tex);
			g_bg[k].sub = (Tex3DS_SubTexture){(u16)g_wk.w[k], (u16)g_wk.h[k], 0.0f, 1.0f, (float)g_wk.w[k] / BG_TEX_W,
			                                  1.0f - (float)g_wk.h[k] / BG_TEX_H};
			g_bg[k].valid = true;
		}
		g_bgFlushTicks += bgNow() - t1;
		for (int k = 0; k < 2; k++) if (!g_wk.ok[k]) diagLog("BACKDROP %s.%c.msbg unreadable or short: this screen has no backdrop", pic, k ? 't' : 'b');
		{
			AudioPlayerStats st;
			audioPlayerStats(&st);
			diagLog("BACKDROP staged pic=%s frames=%u ms=%.0f thread=1 audio_underruns_during_read=%u", pic, g_stage.frames,
			        (double)(bgNow() - g_stage.since) * 1000.0 / SYSCLOCK_ARM11, (unsigned)(st.underruns - g_wkUnder0));
		}
		snprintf(g_bgName, sizeof g_bgName, "%s", pic);
		g_fade = 1.0f;
		memset(&g_stage, 0, sizeof g_stage);
		return true;
	}
#ifdef MSR_HOST_SCREEN_TEXT
	const char *e = getenv("MSR_FE_LOAD_BUDGET_MS");   /* host: a huge value is the old all-at-once read */
	if (e && *e) budgetMs = (unsigned)atoi(e);
#endif
	const u64 deadline = bgNow() + (u64)SYSCLOCK_ARM11 / 1000u * budgetMs;
	g_stage.frames++;
	while (g_stage.slot < 2) {
		BgSlot *slot = &g_bg[g_stage.slot];
		if (!g_stage.f) {
			snprintf(path, sizeof path, "%sbg/%s.%c.msbg", root, pic, g_stage.slot ? 't' : 'b');
			g_stage.f = fopen(path, "rb");
			unsigned char hdr[12] = {0};
			bool ok = g_stage.f && fread(hdr, 1, sizeof hdr, g_stage.f) == sizeof hdr && !memcmp(hdr, "MSBG", 4);
			g_stage.w = hdr[4] | (hdr[5] << 8); g_stage.h = hdr[6] | (hdr[7] << 8);
			ok = ok && (hdr[8] | (hdr[9] << 8)) == BG_TEX_W && (hdr[10] | (hdr[11] << 8)) == BG_TEX_H && g_stage.w &&
			     g_stage.w <= BG_TEX_W && g_stage.h && g_stage.h <= BG_TEX_H;
			if (ok && !slot->inited) {
				slot->inited = C3D_TexInit(&slot->tex, BG_TEX_W, BG_TEX_H, GPU_RGB565);
				if (slot->inited) {
					C3D_TexSetFilter(&slot->tex, GPU_LINEAR, GPU_LINEAR);
					C3D_TexSetWrap(&slot->tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
				}
			}
			if (!ok || !slot->inited) {   /* missing or damaged: this screen has none, as bgLoad leaves it */
				if (g_stage.f) fclose(g_stage.f);
				g_stage.f = NULL;
				g_stage.slot++;
				continue;
			}
			g_stage.done = 0;
		}
		for (;;) {
			const u64 t0 = bgNow();
			const unsigned n = BG_PIXEL_BYTES - g_stage.done < BG_SLICE ? BG_PIXEL_BYTES - g_stage.done : BG_SLICE;
			const bool ok = fread((unsigned char *)slot->tex.data + g_stage.done, 1, n, g_stage.f) == n;
			if (msrHostReadDelay) msrHostReadDelay(n);
			g_bgReadTicks += bgNow() - t0;
			if (!ok) { g_stage.done = 0; break; }
			g_stage.done += n;
			if (g_stage.done >= BG_PIXEL_BYTES) {
				const u64 t1 = bgNow();
				C3D_TexFlush(&slot->tex);
				slot->sub = (Tex3DS_SubTexture){(u16)g_stage.w, (u16)g_stage.h, 0.0f, 1.0f, (float)g_stage.w / BG_TEX_W,
				                                1.0f - (float)g_stage.h / BG_TEX_H};
				slot->valid = true;
				g_bgFlushTicks += bgNow() - t1;
				break;
			}
			if (bgNow() >= deadline) return false;
		}
		fclose(g_stage.f);
		g_stage.f = NULL;
		g_stage.slot++;
		if (g_stage.slot < 2 && bgNow() >= deadline) return false;
	}
	diagLog("BACKDROP staged pic=%s frames=%u ms=%.0f", pic, g_stage.frames,
	        (double)(bgNow() - g_stage.since) * 1000.0 / SYSCLOCK_ARM11);
	snprintf(g_bgName, sizeof g_bgName, "%s", pic);
	g_fade = 1.0f;
	memset(&g_stage, 0, sizeof g_stage);
	return true;
}

void dash3dsHoldBackground(const char *root, const char *pic)
{
	if (!pic || !*pic) return;
	char path[160];
	snprintf(path, sizeof path, "%sbg/%s.b.msbg", root, pic);
	bgHold(path);
	snprintf(path, sizeof path, "%sbg/%s.t.msbg", root, pic);
	bgHold(path);
}

bool dash3dsPrefetchBackground(const char *root, const char *pic)
{
	dash3dsSetBackground(root, pic);
	return g_open && pic && *pic && g_bg[0].valid && g_bg[1].valid;
}

static bool drawBackground(int slot, u8 dim)
{
	BgSlot *b = &g_bg[slot];
	if (!b->valid) return false;
	C2D_Image image = {&b->tex, &b->sub};
	C2D_DrawImageAt(image, 0, 0, 0.05f, NULL, 1.0f, 1.0f);
	if (dim) C2D_DrawRectSolid(0, 0, 0.06f, slot ? 400.0f : 320.0f, 240.0f, C2D_Color32(0, 0, 0, dim));
	return true;
}

static void drawParsedText(const C2D_Text *parsed, float x, float y, float scale, u32 color, u32 flags)
{
	if (flags & C2D_WordWrap) C2D_DrawText(parsed, flags | C2D_WithColor, x, y, 0.5f, scale, scale, color, 300.0f);
	else C2D_DrawText(parsed, flags | C2D_WithColor, x, y, 0.5f, scale, scale, color);
}

static void drawFittedText(const C2D_Text *parsed, float x, float y, float scale, float space, u32 color)
{
	float width, height;
	C2D_TextGetDimensions(parsed, scale, scale, &width, &height);
	if (width > space) scale *= space / width;
	drawParsedText(parsed, x, y, scale, color, 0);
}

static void text(float x, float y, float scale, u32 color, u32 flags, const char *s)
{
	C2D_Text t;
	if (!s || !*s) return;
	if (!C2D_TextParse(&t, g_text, s)) return;
	C2D_TextOptimize(&t);
	drawParsedText(&t, x, y, scale, color, flags);
}

static void label(float x, float y, float scale, u32 color, u32 flags, DashLabel id)
{
	if (g_labelText) drawParsedText(&g_labels[id], x, y, scale, color, flags);
	else text(x, y, scale, color, flags, LABEL_TEXT[id]);
}

static void rect(DashRect r, u32 c) { C2D_DrawRectSolid(r.x, r.y, 0.5f, r.w, r.h, c); }

static DashRect buttonBox(DashButton b, bool on)
{
	DashRect r = dashButtonRect(b);
	rect(r, on ? COL_BTN_ON : COL_BTN);
	return r;
}

static void buttonCaption(DashRect r, const C2D_Text *parsed, const char *caption, u32 color)
{
	C2D_Text local;
	if (!parsed) {
		if (!cacheText(&local, g_text, caption)) return;
		parsed = &local;
	}
	float width, height;
	C2D_TextGetDimensions(parsed, 1.0f, 1.0f, &width, &height);
	if (width <= 0 || height <= 0) return;
	float scale = fminf(0.5f, fminf((r.w - 6.0f) / width, (r.h - 4.0f) / height));
	drawParsedText(parsed, r.x + r.w * 0.5f, r.y + (r.h - height * scale) * 0.5f,
	               scale, color, C2D_AlignCenter);
}

static void labelButton(DashButton b, DashLabel id, bool on)
{
	DashRect r = buttonBox(b, on);
	buttonCaption(r, g_labelText ? &g_labels[id] : NULL, LABEL_TEXT[id], COL_TEXT);
}

static void begin(C3D_RenderTarget *t, u32 clear)
{
	dashBeginPanel(t, clear);
}

/* ---- race dashboard ---- */
/* The race overlay keeps its 400x240 coordinates when the top target is the 800-pixel wide one (render_frame.c). */
static void beginTop(C3D_RenderTarget *t)
{
	C2D_SceneBegin(t);
	if (t->frameBuf.height > 400) C2D_SceneSize(t->frameBuf.width, 400, true);
}

static bool drawMapSegment(float x0, float y0, float x1, float y1)
{
	/* Citro2D constructs a line normal by dividing by its length. */
	return (x0 == x1 && y0 == y1) || C2D_DrawLine(x0, y0, COL_ROAD, x1, y1, COL_ROAD, 2.0f, 0.5f);
}

static bool drawMapRoute(float ox, float oy)
{
	float fx = ox + g_mapXY[0], fy = oy + g_mapXY[1];
	float px = fx, py = fy;
	for (unsigned i = 1; i < g_mapCount; i++) {
		float x = ox + g_mapXY[i * 2], y = oy + g_mapXY[i * 2 + 1];
		if (!drawMapSegment(px, py, x, y)) return false;
		px = x; py = y;
	}
	return drawMapSegment(px, py, fx, fy) &&
	       C2D_DrawRectSolid(fx - 3, fy - 1, 0.5f, 6, 2, COL_TEXT);
}

/* Identity follows the car through overtakes and missing map entries. */
static u32 carColour(int car)
{
	switch (car) {
	case 0: return COL_ACCENT;
	case 2: return C2D_Color32(0x5b, 0xec, 0xaf, 0xff);
	case 3: return C2D_Color32(0xff, 0x83, 0x74, 0xff);
	case 4: return C2D_Color32(0xc7, 0x98, 0xff, 0xff);
	case 5: return C2D_Color32(0xed, 0xf6, 0xff, 0xff);
	default: return COL_OPP;
	}
}

static void drawMap(const DashData *d)
{
	if (!g_map.valid) {
		rect(MAP_BOX, COL_PANEL);
		label(MAP_BOX.x + MAP_BOX.w * 0.5f, MAP_BOX.y + MAP_BOX.h * 0.5f - 8, 0.5f, COL_DIM, C2D_AlignCenter, LABEL_NO_MAP);
		return;
	}
	/* Reuse the same off-screen route. Only the sampled UVs and marker
	 * projection change, including when the driver reaches the map edge. */
	DashMap view = g_map;
	DashRect crop;
	Tex3DS_SubTexture sub = MAP_IMAGE;
	bool zoom = g_mapReady && g_mapZoom && d->playerValid &&
	            dashMapFocus(&g_map, d->playerX, d->playerZ, &view, &crop);
	if (zoom) {
		sub.left = crop.x / MAP_TEXTURE_SIDE;
		sub.right = (crop.x + crop.w) / MAP_TEXTURE_SIDE;
		sub.top = 1.0f - crop.y / MAP_TEXTURE_SIDE;
		sub.bottom = 1.0f - (crop.y + crop.h) / MAP_TEXTURE_SIDE;
	}
	C2D_Image image = {&g_mapTexture, &sub};
	if (g_mapReady && C2D_DrawImageAt(image, MAP_BOX.x, MAP_BOX.y, 0.5f, NULL, 1.0f, 1.0f)) {
		g_mapCachedFrames++;
	} else {
		rect(MAP_BOX, COL_PANEL);
		view = g_map;
		zoom = false;
		drawMapRoute(0.0f, 0.0f);
		g_mapLineFrames++;
	}
	DashRivalMarker markers[DASH_MAX_OPPONENTS];
	u32 colors[DASH_MAX_OPPONENTS];
	unsigned count = 0;
	for (unsigned i = 0; i < d->opponents && i < DASH_MAX_OPPONENTS; i++) {
		float sx, sy;
		dashMapProject(&view, d->oppX[i], d->oppZ[i], &sx, &sy);
		if (dashRivalMarker(MAP_BOX, sx, sy, zoom, &markers[count])) colors[count++] = carColour(d->oppCar[i]);
	}
	float x = 0, y = 0;
	bool player = d->playerValid && isfinite(d->playerYaw);
	if (player) {
		dashMapProject(&view, d->playerX, d->playerZ, &x, &y);
		player = isfinite(x) && isfinite(y);
	}
	if (player) {
		x = fminf(MAP_BOX.x + MAP_BOX.w - 8, fmaxf(MAP_BOX.x + 8, x));
		y = fminf(MAP_BOX.y + MAP_BOX.h - 8, fmaxf(MAP_BOX.y + 8, y));
		if (g_mapReady) {
			DashRect hint = dashMapArrange(MAP_BOX, x, y, markers, count);
			if (hint.w > 0) {
				rect(hint, COL_BTN);
				label(hint.x + hint.w * 0.5f, hint.y + 2, 0.41f, zoom ? COL_ACCENT : COL_TEXT,
				      C2D_AlignCenter, zoom ? LABEL_ZOOM_OUT : LABEL_ZOOM_IN);
			}
		}
	}
	for (unsigned i = 0; i < count; i++) {
		DashRivalMarker m = markers[i];
		u32 color = colors[i];
		if (m.dx || m.dy) {
			float bx = m.x - 2 * m.dx, by = m.y - 2 * m.dy;
			C2D_DrawTriangle(m.x + 4 * m.dx, m.y + 4 * m.dy, color, bx - 3 * m.dy, by + 3 * m.dx, color,
			                 bx + 3 * m.dy, by - 3 * m.dx, color, 0.5f);
		} else C2D_DrawCircleSolid(m.x, m.y, 0.5f, 3.0f, color);
	}
	if (player) {
		/* yaw zero points up, positive X is left in the route projection. */
		float dx = -sinf(d->playerYaw), dy = -cosf(d->playerYaw);
		for (int r = 6; r >= 4; r -= 2) {
			u32 color = r == 6 ? COL_BG : COL_ACCENT;
			float bx = x - dx * (r - 1), by = y - dy * (r - 1);
			C2D_DrawTriangle(x + dx * (r + 2), y + dy * (r + 2), color,
			                 bx - dy * r, by + dx * r, color, bx + dy * r, by - dx * r, color, 0.5f);
		}
	}
}

/* Times, completed laps and standings usually survive many dashboard
 * updates. Keeping the parsed glyphs avoids both snprintf and the system
 * font lookup on those frames. With no cache, use this frame's text pool. */
static void prepareTiming(const DashData *d)
{
	TimingValues v = {.ms = { d->split1Ms, d->split2Ms, d->lastMs, d->bestMs }};
	if (d->standingsCount > 1) {
		v.cars = d->standingsCount > 6 ? 6 : d->standingsCount;
		for (unsigned i = 0; i < v.cars; i++) {
			int car = v.row[i] = d->standingsOrder[i];
			if (car > 0 && car <= DASH_MAX_OPPONENTS) dashRivalName(d->standingCar[car], v.name[i]);
		}
	} else {
		v.laps = d->lapHistoryCount > 4 ? 4 : d->lapHistoryCount;
		v.firstLap = d->lapHistoryFirst;
		for (unsigned i = 0; i < v.laps; i++) v.row[i] = d->lapHistoryMs[i];
	}
	if (g_timing.ready && !memcmp(&v, &g_timing.values, sizeof v)) return;
	g_timing.values = v;
	C2D_TextBuf buffer = g_timing.buffer;
	g_timing.ready = buffer != NULL;
	if (buffer) C2D_TextBufClear(buffer);
	else buffer = g_text;
	static const char *const title[] = {"S1  ", "S2  ", "LAST", "BEST"};
	static const char *const place[] = {"1st", "2nd", "3rd", "4th", "5th", "6th"};
	for (unsigned i = 0; i < 4 + v.cars + v.laps; i++) {
		char time[16], line[32];
		if (i < 4) {
			dashFormatTime(v.ms[i], time, sizeof time);
			snprintf(line, sizeof line, "%s %s", title[i], time);
		} else if (v.cars) {
			int car = v.row[i - 4];
			if (car == 0) snprintf(line, sizeof line, "%s  YOU", place[i - 4]);
			else if (v.name[i - 4][0]) snprintf(line, sizeof line, "%s  %s", place[i - 4], v.name[i - 4]);
			else snprintf(line, sizeof line, "%s  CPU %d", place[i - 4], car);
		} else {
			dashFormatTime(v.row[i - 4], time, sizeof time);
			snprintf(line, sizeof line, "L%u   %s", v.firstLap + (i - 4), time);
		}
		if (!cacheText(&g_timing.line[i], buffer, line)) {
			g_timing.ready = false;
			if (buffer != g_text) cacheText(&g_timing.line[i], g_text, line);
		}
		if (i >= 4 && v.cars) {
			float width, height, scale = v.cars == 6 ? 0.41f : 0.48f;
			C2D_TextGetDimensions(&g_timing.line[i], scale, scale, &width, &height);
			g_timing.rowScale[i - 4] = width > 123 ? scale * 123 / width : scale;
		}
	}
}

/* The right panel is a touch target. Read the car's actual quantised
 * controls so a trigger ramp, braking or counter-steer is visible here. */
static void drawLivePanel(const DashData *d)
{
	label(178, 26, 0.42f, COL_TEXT, 0, LABEL_INPUTS);
	label(310, 26, 0.42f, COL_ACCENT, C2D_AlignRight, LABEL_BACK);
	label(178, 45, 0.46f, COL_DIM, 0, LABEL_STEER);
	label(178, 64, 0.46f, COL_DIM, 0, LABEL_GAS);
	label(178, 83, 0.46f, COL_DIM, 0, LABEL_BRAKE);
	for (int i = 0; i < 3; ++i) C2D_DrawRectSolid(229, 50 + 19 * i, 0.5f, 80, 6, COL_BTN);
	C2D_DrawRectSolid(268, 48, 0.5f, 2, 10, COL_DIM);
	C2D_DrawRectSolid(266 + ((int)d->steer - 127) * (37.0f / 128.0f), 47, 0.5f, 6, 12, COL_ACCENT);
	if (d->throttle) C2D_DrawRectSolid(229, 69, 0.5f, 80 * (d->throttle / 255.0f), 6, COL_GOOD);
	if (d->brake) C2D_DrawRectSolid(229, 88, 0.5f, 80 * (d->brake / 255.0f), 6, COL_BAD);
	C2D_DrawRectSolid(178, 103, 0.5f, 132, 1, COL_BTN);

	const DashTrace *trace = d->trace;
	char rate[24];
	if (trace->count) snprintf(rate, sizeof rate, "%.1f FPS", (double)dashTraceRate(trace));
	else snprintf(rate, sizeof rate, "-- FPS");
	text(178, 109, 0.54f, COL_TEXT, 0, rate);
	const bool recording = diagRaceRecording();
	label(245, 27, 0.36f, recording ? COL_GOOD : COL_BAD, C2D_AlignCenter, recording ? LABEL_REC : LABEL_NO_LOG);
	if (recording) {
		DashRect mark = dashMarkRect();
		rect(mark, COL_BTN);
		label(mark.x + mark.w * 0.5f, mark.y + 5, 0.42f, d->marked ? COL_GOOD : COL_ACCENT,
		     C2D_AlignCenter, d->marked ? LABEL_MARKED : LABEL_MARK);
	}
	/* The last 32 frame intervals, oldest on the left. One pixel per ms. */
	C2D_DrawRectSolid(180, 132, 0.5f, 128, 44, COL_BG);
	for (unsigned j = 0; j < trace->count; ++j) {
		unsigned i = (trace->next + DASH_HISTORY - trace->count + j) % DASH_HISTORY;
		float ms = trace->ms[i], height = fminf(44.0f, ms);
		u32 color = ms < 25.0f ? COL_GOOD : ms < 42.0f ? COL_ACCENT : COL_BAD;
		float x = 180 + 4 * (DASH_HISTORY - trace->count + j);
		C2D_DrawRectSolid(x, 176 - height, 0.5f, 3, height, color);
	}
	label(180, 179, 0.4f, COL_GOOD, 0, LABEL_FAST);
	label(244, 179, 0.4f, COL_ACCENT, C2D_AlignCenter, LABEL_STEADY);
	label(308, 179, 0.4f, COL_BAD, C2D_AlignRight, LABEL_LATE);
}

void dash3dsDrawRace(C3D_RenderTarget *top, const DashData *d, bool refreshBottom)
{
	if (!g_open || !d) return;
	char buf[64], t1[16], currentTime[16];
	const bool topHud = !d->demoMode && !camFlybyActive() && !camTvActive() && top && d->lap && d->hudCovered && hudTop3dsReady();
	C2D_TextBufClear(g_text);
	C2D_Prepare();
	C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
	/* AZ: C2D_Prepare leaves blending alone; the race pass ends with opaque ONE/ZERO, which drew every glyph as a solid box. */
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA);
	C3D_AlphaTest(false, GPU_ALWAYS, 0);   /* overlay: never depth-tested against the 3D scene */
	if (d->demoMode && top) {
		/* V15 + D14: retail Attract Demo in-race overlay (0x8c078bd4) centred in 4:3 top frame (x=40..360). */
		AttractOverlayState ao;
		attractOverlayEval(d->demoElapsedSec, &ao);
		beginTop(top);
		if (hudTop3dsReady()) {
			hudTop3dsDrawAttract(ao.bannerIndex, ao.bannerAlpha, ao.showRecIcon, ao.showPressStart);
		} else {
			if (ao.showRecIcon)
				C2D_DrawCircleSolid(58, 210, 0.5f, 4.0f, C2D_Color32(0xE0, 0x30, 0x30, 128));
			text(64, 205, 0.45f, C2D_Color32(0x80, 0xCF, 0x80, 128), 0, "REC");
			if (ao.showPressStart)
				text(336, 205, 0.5f, C2D_Color32(0xA0, 0xA0, 0xA0, 128), C2D_AlignRight, "PRESS START BUTTON");
			if (ao.bannerIndex >= 0 && ao.bannerAlpha > 0.01f) {
				u8 ba = (u8)(ao.bannerAlpha * 128.0f + 0.5f);
				snprintf(buf, sizeof buf, "DEMO %d", ao.bannerIndex + 1);
				text(52, 35, 0.45f, C2D_Color32(0x80, 0xCF, 0x80, ba), 0, buf);
			}
		}
	} else if (camFlybyActive()) {
		/* The original draws no race HUD over the flyby (0x8c073a8a), only its two caption lines (0x8c0740c4). */
		if (top && hudTop3dsReady() && d->flybyClockValid && camFlybyCity()[0] && camFlybyArea()[0]) {
			beginTop(top);
			hudTop3dsDrawFlyby(camFlybyCity(), camFlybyArea(), d->flybyHour, d->flybyMinute);
		}
	} else if (camTvActive()) {
		/* The original draws no race HUD over 1P post-finish TV cameras (0x8c0739f0:54-67). */
	} else if (topHud) {
		HudState hs = d->hud;
		hs.rpm = d->rpm;
		hs.max_revs = d->maxRevs;
		hs.gear = d->gear;
		hs.speed = (int)fabsf(d->speed);   /* the original truncates (0x8c0ad7cc) */
		hs.units = d->metric ? "KPH" : "MPH";
		beginTop(top);
		hudTop3dsDraw(&hs);
	} else if (top && d->lap) {
		if (hudTop3dsReady() && g_hudSkipped != d->hud.mode) {
			g_hudSkipped = d->hud.mode;
			diagLog("HUD mode=%d subtype=%d not ported in the original HUD; using the port's lap clock",
			        d->hud.mode, d->hud.subtype);
		}
		/* Minimal top HUD: clock and starting countdown. */
		beginTop(top);
		C2D_DrawRectSolid(150, 2, 0.5f, 100, 20, C2D_Color32(0, 0, 0, 0x90));
		dashFormatTime(d->currentMs, currentTime, sizeof currentTime);
		text(200, 3, 0.55f, COL_TEXT, C2D_AlignCenter, currentTime);
		if (d->countdown > 0) {
			snprintf(buf, sizeof buf, "%d", d->countdown);
			text(200, 90, 1.6f, COL_ACCENT, C2D_AlignCenter, buf);
		}
	}
	if (!refreshBottom) return;
	if (!d->mapHidden && g_mapPending) {
		g_mapPending = false;
		dashBeginPanel(g_mapTarget, COL_PANEL);
		g_mapReady = drawMapRoute(-MAP_BOX.x, -MAP_BOX.y);
		/* The bottom clear flushes and splits the off-screen commands before
		 * the following dashboard draw samples the texture. */
	}
	begin(g_bottom, COL_BG);
	/* header: phase / objective / kudos */
	snprintf(buf, sizeof buf, "%s%s%s", d->phase ? d->phase : "", d->objective && *d->objective ? "  " : "",
	         d->objective ? d->objective : "");
	const float headerWidth = dashButtonRect(d->nightPanel ? DASH_BTN_NIGHT : DASH_BTN_DEBUG).x - 8;
	if (d->nightPanel) {
		DashRect r = dashButtonRect(DASH_BTN_NIGHT);
		rect(r, COL_BTN);
		label(r.x + r.w * 0.5f, r.y + 4, 0.46f, d->nightLift ? COL_ACCENT : COL_DIM, C2D_AlignCenter,
		      d->nightLift == 2 ? LABEL_NIGHT_HIGH : d->nightLift ? LABEL_NIGHT : LABEL_ORIGINAL);
	}
	{
		DashRect r = dashButtonRect(DASH_BTN_DEBUG);
		C2D_Text header;
		if (*buf && cacheText(&header, g_text, buf))
			drawFittedText(&header, 4, 3, 0.45f, headerWidth, COL_DIM);
		rect(r, COL_BTN);
		label(r.x + r.w * 0.5f, r.y + 3, 0.45f, COL_TEXT, C2D_AlignCenter, LABEL_DEBUG);
	}
	if (d->soundNotice && *d->soundNotice) {
		C2D_Text notice;
		if (cacheText(&notice, g_text, d->soundNotice)) drawFittedText(&notice, 4, 12, 0.38f, headerWidth, COL_BAD);
	}
	if (!d->mapHidden) drawMap(d);
	/* right panel */
	const float rx = 172, rw = 144;
	C2D_DrawRectSolid(rx, 24, 0.5f, rw, 176, COL_PANEL);
	if (d->trace) {
		drawLivePanel(d);
	} else if (topHud) {
		/* D15 / V13: original HUD is on the top screen, so the bottom panel shows splits, lap times and
		 * standings without repeating speed, gear, rev bar, live lap clock or Kudos. */
		prepareTiming(d);
		label(rx + 6, 26, 0.42f, COL_DIM, 0, LABEL_TIMING);
		label(rx + rw - 6, 26, 0.42f, COL_ACCENT, C2D_AlignRight, LABEL_LIVE);
		for (unsigned i = 0; i < 4; i++)
			drawParsedText(&g_timing.line[i], rx + 6, 40 + 14 * i, 0.48f, i < 2 ? COL_TEXT : COL_DIM, 0);
		if (d->deltaValid) {
			dashFormatDelta(d->deltaMs, t1, sizeof t1);
			snprintf(buf, sizeof buf, "%s %s", d->deltaLabel ? d->deltaLabel : "DELTA", t1);
			text(rx + 6, 96, 0.46f, d->deltaMs <= 0 ? COL_GOOD : COL_BAD, 0, buf);
		}
		C2D_DrawRectSolid(rx + 6, 112, 0.5f, rw - 12, 1, COL_BTN);
		const TimingValues *v = &g_timing.values;
		if (v->cars) {
			const float top = v->cars == 6 ? 127.0f : 129.0f;
			const float step = v->cars == 6 ? 11.8f : 13.5f;
			for (unsigned i = 0; i < v->cars; i++)
				C2D_DrawRectSolid(rx + 6, top + i * step + 3, 0.5f, 5, 6, carColour(v->row[i]));
			label(rx + 6, 115, 0.42f, COL_DIM, 0, LABEL_STANDINGS);
			for (unsigned i = 0; i < v->cars; i++)
				drawParsedText(&g_timing.line[i + 4], rx + 15, top + i * step, g_timing.rowScale[i],
				               v->row[i] == 0 ? COL_ACCENT : COL_TEXT, 0);
		} else {
			label(rx + 6, 115, 0.42f, COL_DIM, 0, LABEL_LAPS);
			for (unsigned i = 0; i < v->laps; i++)
				drawParsedText(&g_timing.line[i + 4], rx + 6, 130.0f + (float)i * 15.0f, 0.48f,
				               v->row[i] == d->bestMs ? COL_GOOD : COL_TEXT, 0);
			if (!v->laps) label(rx + 6, 132, 0.46f, COL_DIM, 0, LABEL_NO_LAPS);
		}
	} else {
		snprintf(buf, sizeof buf, "%.0f", d->speed < 0 ? -d->speed : d->speed);
		text(rx + 70, 24, 1.25f, COL_TEXT, C2D_AlignRight, buf);
		label(rx + 74, 46, 0.45f, COL_DIM, 0, d->metric ? LABEL_KMH : LABEL_MPH);
		if (d->gearboxAvailable) {
			dashFormatGear(d->gear, t1, sizeof t1);
			text(rx + 128, 24, 1.25f, COL_ACCENT, C2D_AlignCenter, t1);
			label(rx + 128, 60, 0.4f, COL_DIM, C2D_AlignCenter, d->manual ? LABEL_MANUAL_CAPS : LABEL_AUTO_CAPS);
			if (d->handbrake) label(rx + 6, 60, 0.4f, COL_ACCENT, 0, LABEL_HANDBRAKE);
			else label(rx + 6, 60, 0.4f, COL_DIM, 0, d->manual ? LABEL_SHIFT_KEYS : LABEL_REVERSE_KEY);
		}
		if (d->gearboxAvailable && d->maxRevs > d->idleRpm) {
			float f = dashRevFraction(d->rpm, d->idleRpm, d->maxRevs);
			C2D_DrawRectSolid(rx + 6, 76, 0.5f, rw - 12, 10, COL_BTN);
			C2D_DrawRectSolid(rx + 6, 76, 0.5f, (rw - 12) * f, 10, f > 0.88f ? COL_BAD : COL_GOOD);
		}
		if (d->lap) {
			unsigned lap=d->laps && d->lap>d->laps ? d->laps : d->lap;
			if (d->stages>1 && d->laps)
				snprintf(buf,sizeof buf,"C%u/%u  LAP %u/%u",d->stage,d->stages,lap,d->laps);
			else if (d->laps) snprintf(buf,sizeof buf,"LAP %u/%u",lap,d->laps);
			else snprintf(buf, sizeof buf, "LAP %u", d->lap);
			text(rx + 6, 90, 0.6f, COL_TEXT, 0, buf);
			dashFormatTime(d->currentMs, currentTime, sizeof currentTime);
			snprintf(buf, sizeof buf, "%s  %s", d->remainingClock ? "LEFT" : "NOW", currentTime);
			text(rx + 6, 110, 0.5f, COL_TEXT, 0, buf);
			dashFormatTime(d->lastMs, t1, sizeof t1);
			snprintf(buf, sizeof buf, "LAST %s", t1); text(rx + 6, 126, 0.5f, COL_DIM, 0, buf);
			dashFormatTime(d->bestMs, t1, sizeof t1);
			snprintf(buf, sizeof buf, "BEST %s", t1); text(rx + 6, 142, 0.5f, COL_DIM, 0, buf);
			if (d->deltaValid) {
				dashFormatDelta(d->deltaMs, t1, sizeof t1);
				snprintf(buf, sizeof buf, "%s %s", d->deltaLabel ? d->deltaLabel : "TARGET", t1);
				text(rx + 6, 160, 0.5f, d->deltaMs <= 0 ? COL_GOOD : COL_BAD, 0, buf);
			}
		} else if (d->circuit) {
			text(rx + 6, 90, 0.55f, COL_TEXT, 0, d->circuit);
		}
		text(rx + 6, 180, 0.45f, COL_ACCENT, 0, d->kudos);
	}
	/* touch buttons */
	labelButton(DASH_BTN_PAUSE, LABEL_PAUSE, false);
	labelButton(DASH_BTN_RESTART, LABEL_RESTART, false);
	if (d->cameraName && !strcmp(d->cameraName, "Behind"))
		labelButton(DASH_BTN_CAMERA, LABEL_CAM_CHASE, false);
	else if (d->cameraName && !strcmp(d->cameraName, "Hover"))
		labelButton(DASH_BTN_CAMERA, LABEL_CAM_HIGH, false);
	else if (d->cameraName && !strcmp(d->cameraName, "Bumper"))
		labelButton(DASH_BTN_CAMERA, LABEL_CAM_BUMPER, false);
	else if (d->cameraName && !strcmp(d->cameraName, "In-car"))
		labelButton(DASH_BTN_CAMERA, LABEL_CAM_IN_CAR, false);
	else if (d->cameraName && !strcmp(d->cameraName, "Chase"))
		labelButton(DASH_BTN_CAMERA, LABEL_CAM_CHASE_VIEW, false);
	else {
		snprintf(buf, sizeof buf, "Cam %s", d->cameraName ? d->cameraName : "");
		buttonCaption(buttonBox(DASH_BTN_CAMERA, false), NULL, buf, COL_TEXT);
	}
	if (d->gearboxAvailable) labelButton(DASH_BTN_GEARBOX, d->manual ? LABEL_MANUAL : LABEL_AUTO, d->manual);
	else {
		DashRect gearbox = buttonBox(DASH_BTN_GEARBOX, false);
		buttonCaption(gearbox, g_labelText ? &g_labels[LABEL_GEARBOX] : NULL, LABEL_TEXT[LABEL_GEARBOX], COL_DIM);
	}
	const bool muted = !d->soundAvailable || (d->soundNotice && *d->soundNotice);
	DashLabel sound = muted ? LABEL_MUTED : d->soundOn ? LABEL_SOUND_ON : LABEL_SOUND_OFF;
	labelButton(DASH_BTN_SOUND, sound, d->soundOn && !muted);
}

static bool cacheMenuRow(C2D_Text *out, C2D_TextBuf buffer, const char *row)
{
	/* The frontend pack uses Latin-1. Citro2D parses UTF-8. */
	char utf8[2 * 80 + 1];
	char *dst = utf8;
	const unsigned char *src = (const unsigned char *)row;
	for (int i = 0; i < 80 && src[i]; i++) {
		if (src[i] >= 0x80) {
			*dst++ = (char)(0xc0 | (src[i] >> 6));
			*dst++ = (char)(0x80 | (src[i] & 0x3f));
		} else {
			*dst++ = (char)src[i];
		}
	}
	*dst = '\0';
	return cacheText(out, buffer, utf8);
}

static const char *menuRowLabel(const DashMenuRow *row, const char *line)
{
	return row->item || !strncmp(line, "! ", 2) ? line + 2 : line;
}

/* A long event name must not squeeze its unlock requirement into the
 * circuit number. Parse both fields together so the text cache and the
 * transient fallback use exactly the same label and status. */
static bool parseCaption(MenuCaption *caption, C2D_TextBuf buf, const char *s, bool item)
{
	const char *tab = item ? strchr(s, '\t') : NULL;
	caption->split = tab && tab > s && tab[1];
	if (!caption->split) return cacheMenuRow(&caption->label, buf, s);
	char name[MENUS_VIEW_COLS + 1];
	size_t n = (size_t)(tab - s);
	memcpy(name, s, n);
	name[n] = '\0';
	const char *status = tab + 1;
	caption->locked = !strncmp(status, "LOCKED ", 7);
	caption->available = !strcmp(status, "ON SD");
	return cacheMenuRow(&caption->label, buf, name) &&
	       cacheMenuRow(&caption->badge, buf, status + (caption->locked ? 7 : 0));
}

static bool prepareMenuText(const MenusViewLines lines)
{
	if (!g_menuText) return false;
	if (g_menuTextValid && !memcmp(lines, g_menuLines, sizeof g_menuLines)) return true;
	g_menuTextValid = false;
	C2D_TextBufClear(g_menuText);
	dashMenuLayoutNative(&g_menuLayout, lines, MENUS_VIEW_ROWS);
	for (int i = 0; i < g_menuLayout.count; i++) {
		const DashMenuRow *row = &g_menuLayout.row[i];
		const char *s = menuRowLabel(row, lines[row->line]);
		if (*s && !parseCaption(&g_menuRows[i], g_menuText, s, row->item)) return false;
	}
	memcpy(g_menuLines, lines, sizeof g_menuLines);
	g_menuTextValid = true;
	return true;
}

static void drawScrollArrow(DashRect box, bool up)
{
	if (!box.w) return;
	rect(box, MENU_ROW);
	const float x = box.x + box.w * 0.5f, y = box.y + box.h * 0.5f;
	const float direction = up ? -1.0f : 1.0f;
	C2D_DrawTriangle(x - 4.0f, y - 2.0f * direction, COL_TEXT,
	                 x + 4.0f, y - 2.0f * direction, COL_TEXT,
	                 x, y + 3.0f * direction, COL_TEXT, 0.5f);
}

/* ---- 3DS-native frontend: art on both screens, touch list below, description above ---- */
#define GLASS       C2D_Color32(0x05, 0x0a, 0x14, 0xb4)
#define GLASS_EDGE  C2D_Color32(0x6a, 0x80, 0xa0, 0x78)
#define RED_HI      C2D_Color32(0xd4, 0x26, 0x2c, 0xf0)
#define RED_LO      C2D_Color32(0x6e, 0x0e, 0x13, 0xf0)
static char g_help[4][72];          /* description for the top screen, word-wrapped */
static int g_helpLines;
static char g_title[48];
static char g_pageTitle[48];        /* explicit page name from the caller; wins over the first view line */            /* page heading for the top screen */

static void glass(float x, float y, float w, float h)
{
	C2D_DrawRectSolid(x, y, 0.3f, w, h, GLASS);
	C2D_DrawRectSolid(x, y, 0.31f, w, 1, GLASS_EDGE);
	C2D_DrawRectSolid(x, y + h - 1, 0.31f, w, 1, C2D_Color32(0, 0, 0, 0x90));
}

static void drawFade(float w)
{
	if (g_fade > 0.0f) C2D_DrawRectSolid(0, 0, 0.95f, w, 240.0f, C2D_Color32(0, 0, 0, (u8)(g_fade * 255.0f)));
}

static void wrapHelp(const MenusViewLines lines, const DashMenuLayout *layout)
{
	char all[512];
	size_t n = 0;
	all[0] = '\0';
	g_helpLines = 0;
	for (int i = layout->helpFrom; i < layout->helpTo && i < MENUS_VIEW_ROWS; i++) {
		const char *l = lines[i];
		if (!*l || !strncmp(l, "! ", 2)) continue;
		n += (size_t)snprintf(all + n, sizeof all - n, "%s%s", n ? " " : "", l);
		if (n >= sizeof all - 1) break;
	}
	const char *p = all;
	while (*p && g_helpLines < 4) {
		while (*p == ' ') p++;
		size_t len = strlen(p), take = len > 52 ? 52 : len;
		if (len > 52) { while (take > 20 && p[take] != ' ') take--; }
		if (take >= sizeof g_help[0]) take = sizeof g_help[0] - 1;
		memcpy(g_help[g_helpLines], p, take);
		g_help[g_helpLines][take] = '\0';
		g_helpLines++;
		p += take;
	}
}

static float drawMenuBadge(const MenuCaption *c, DashRect r)
{
	const float right = r.x + r.w - 5, cy = r.y + r.h * 0.5f;
	const float width = c->locked || c->available ? 60 : 86;
	const float left = right - width;
	float w, h, scale = 0.48f, space = width - (c->locked ? 21 : 8);
	C2D_TextGetDimensions(&c->badge, scale, scale, &w, &h);
	if (w > space) { scale *= space / w; h *= space / w; }
	C2D_DrawRectSolid(left, cy - 9, 0.33f, width, 18, GLASS);
	if (c->locked) {
		/* An outlined shackle and a solid body. Keep the threshold aligned. */
		C2D_DrawRectSolid(left + 6, cy - 6, 0.34f, 6, 2, COL_DIM);
		C2D_DrawRectSolid(left + 5, cy - 5, 0.34f, 2, 5, COL_DIM);
		C2D_DrawRectSolid(left + 11, cy - 5, 0.34f, 2, 5, COL_DIM);
		C2D_DrawRectSolid(left + 4, cy - 1, 0.34f, 10, 7, COL_DIM);
	}
	drawParsedText(&c->badge, c->locked ? right - 4 : left + width * 0.5f, cy - h * 0.5f, scale,
	               c->available ? COL_GOOD : c->locked ? COL_TEXT : COL_ACCENT,
	               c->locked ? C2D_AlignRight : C2D_AlignCenter);
	return left;
}

static void beginMenu(void)
{
	C2D_TextBufClear(g_text);
	C2D_Prepare();
	C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
	/* AZ: C2D_Prepare leaves blending alone; the race pass ends with opaque ONE/ZERO, which drew every glyph as a solid box. */
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA);
	C3D_AlphaTest(false, GPU_ALWAYS, 0);
	begin(g_bottom, MENU_BG);
	/* the title/splash art is a full-screen logo already shown above: keep the touch screen calm */
	const bool splashArt = !strcmp(g_bgName, "PIC_MSR_LOGO") || !strcmp(g_bgName, "PIC_SEGA") ||
	                       !strcmp(g_bgName, "PIC_KUDOS_SCREEN") || !strcmp(g_bgName, "PIC_ADX") ||
	                       !strcmp(g_bgName, "PIC_BIZARRE");
	drawBackground(0, splashArt ? 205 : 130);
}

static void drawMenu(const MenusViewLines lines, DashMenuLayout *layout, const char *footer, const char *backLabel, int shortcut)
{
	if (!g_open) return;
	beginMenu();
	bool cached = prepareMenuText(lines);
	if (cached) *layout = g_menuLayout;
	else dashMenuLayoutNative(layout, lines, MENUS_VIEW_ROWS);
	wrapHelp(lines, layout);
	g_title[0] = '\0';
	if (g_pageTitle[0]) snprintf(g_title, sizeof g_title, "%s", g_pageTitle); else
	if (lines[0][0] && strncmp(lines[0], "! ", 2) && lines[0][0] != '>' && lines[0][1] != '-') snprintf(g_title, sizeof g_title, "%s", lines[0]);
	for (int i = 0; i < layout->count; i++) {
		const DashMenuRow *r = &layout->row[i];
		const char *line = lines[r->line];
		const char *s = menuRowLabel(r, line);
		const bool notice = !strncmp(line, "! ", 2);
		const bool heading = !r->item && r->line == 0 && !notice;
		MenuCaption scratch;
		const MenuCaption *caption = &g_menuRows[i];
		if (*s && !cached) {
			if (!parseCaption(&scratch, g_text, s, r->item)) continue;
			caption = &scratch;
		}
		const C2D_Text *parsed = &caption->label;
		float tw = 0, th = 0;
		float scale = heading ? 0.72f : 0.48f;
		u32 color = heading || notice ? COL_TEXT : COL_DIM;
		if (r->item) {
			const bool selected = r->itemIndex == layout->cursorItem;
			scale = r->r.h >= 38.0f ? 0.72f : r->r.h >= 28.0f ? 0.62f : r->r.h >= 24.0f ? 0.56f : 0.5f;
			if (selected) {
				C2D_DrawRectangle(r->r.x, r->r.y, 0.3f, r->r.w, r->r.h, RED_HI, RED_HI, RED_LO, RED_LO);
				C2D_DrawRectSolid(r->r.x, r->r.y, 0.31f, r->r.w, 1, C2D_Color32(0xff, 0xb0, 0xb0, 0xc0));
				C2D_DrawRectSolid(r->r.x, r->r.y, 0.32f, 4, r->r.h, C2D_Color32(0xff, 0xff, 0xff, 0xff));
			} else {
				glass(r->r.x, r->r.y, r->r.w, r->r.h);
			}
			color = !r->enabled ? C2D_Color32(0xa0, 0xa8, 0xb8, 0xff) : selected ? C2D_Color32(0xff, 0xff, 0xff, 0xff) : C2D_Color32(0xe6, 0xea, 0xf2, 0xff);
		} else if (heading) {
			if (*s && parsed) C2D_TextGetDimensions(parsed, scale, scale, &tw, &th);
			float w = fminf(tw + 44.0f, 300.0f);
			C2D_DrawRectSolid(0, r->r.y - 2, 0.3f, w + 10.0f, r->r.h + 2, GLASS);
			C2D_DrawRectSolid(0, r->r.y - 2, 0.31f, w + 10.0f, 1, GLASS_EDGE);
			C2D_DrawRectSolid(10, r->r.y + 3, 0.32f, 5, r->r.h - 6, RED_HI);
		} else if (notice) {
			glass(r->r.x, r->r.y, r->r.w, r->r.h);
			C2D_DrawRectSolid(r->r.x, r->r.y, 0.32f, 3, r->r.h, COL_ACCENT);
		}
		if (!*s) continue;
		C2D_TextGetDimensions(parsed, scale, scale, &tw, &th);
		float x = r->r.x + (r->item ? 14.0f : heading ? 24.0f : 8.0f);
		float space = r->r.x + r->r.w - x - 8.0f;
		if (caption->split) space = drawMenuBadge(caption, r->r) - x - 5.0f;
		if (tw > space && tw > 0) { scale *= space / tw; th *= space / tw; }
		drawParsedText(parsed, x, r->r.y + (r->r.h - th) * 0.5f, scale, color, 0);
	}
	drawScrollArrow(layout->scrollUp, true);
	drawScrollArrow(layout->scrollDown, false);
	if (footer && (layout->items || backLabel)) {
		if (backLabel) {
			layout->back = (DashRect){10, 208, 96, 26};
			glass(layout->back.x, layout->back.y, layout->back.w, layout->back.h);
			C2D_DrawRectSolid(10, 208, 0.32f, 4, 26, COL_DIM);
			text(60, 213, 0.52f, COL_TEXT, C2D_AlignCenter, backLabel);
		}
		const float left = backLabel ? 116.0f : 10.0f;
		C2D_Text hint;
		if (layout->items && shortcut != DASH_MENU_NONE) {
			const bool stereo = shortcut == DASH_MENU_STEREO;
			const bool setup = shortcut == DASH_MENU_HANDHELD;
			DashRect *button = stereo ? &layout->stereo : setup ? &layout->handheld : &layout->quick;
			*button = (DashRect){116, 208, 194, 26};
			glass(116, 208, 194, 26);
			C2D_DrawRectSolid(116, 208, 0.32f, 4, 26, COL_ACCENT);
			text(213, 213, 0.52f, COL_TEXT, C2D_AlignCenter, stereo ? "X  Car Stereo" : setup ? footer : "Y  Grid & rules");
		} else if (layout->items && cacheText(&hint, g_text, footer)) {
			float width, height;
			const float available = 310.0f - left;
			C2D_TextGetDimensions(&hint, 0.5f, 0.5f, &width, &height);
			float scale = width > available ? 0.5f * available / width : 0.5f;
			drawParsedText(&hint, 310, 214, scale, COL_DIM, C2D_AlignRight);
		}
	}
	drawFade(320.0f);
	if (!g_top) { g_fade = fmaxf(0.0f, g_fade - 0.1f); }
}

void dash3dsDrawMenu(const MenusViewLines lines, DashMenuLayout *layout, const char *footer, const char *backLabel)
{
	drawMenu(lines, layout, footer, backLabel, DASH_MENU_NONE);
}

void dash3dsDrawPause(const MenusViewLines lines, DashMenuLayout *layout, const char *backLabel)
{
	drawMenu(lines, layout, "", backLabel, DASH_MENU_STEREO);
}

void dash3dsDrawSettings(const MenusViewLines lines, DashMenuLayout *layout, const char *backLabel, bool saved)
{
	drawMenu(lines, layout, saved ? "Y  3DS setup   Saved to SD" : "Y  3DS setup", backLabel, DASH_MENU_HANDHELD);
}

void dash3dsDrawQuickSetup(const MenusViewLines lines, DashMenuLayout *layout, const char *backLabel)
{
	drawMenu(lines, layout, "", backLabel, DASH_MENU_QUICK);
}

static void panelLabel(const char *value, float x, float y, float width, float scale, u32 colour)
{
	C2D_Text parsed;
	if (!cacheText(&parsed, g_text, value)) return;
	float w, h;
	C2D_TextGetDimensions(&parsed, scale, scale, &w, &h);
	if (w > width) { scale *= width / w; h *= width / w; }
	drawParsedText(&parsed, x, y - h * 0.5f, scale, colour, C2D_AlignCenter);
}

void dash3dsDrawQuickPanel(const MenusFlow *flow, const QuickPanel *panel)
{
	if (!g_open) return;
	beginMenu();
	snprintf(g_title, sizeof g_title, "Race Setup");
	C2D_DrawRectSolid(0, 0, 0.2f, 320, 240, GLASS);
	char label[32];
	snprintf(label, sizeof label, "Rivals   %d / 5", menusQuickOppCount(flow));
	text(10, 3, 0.61f, COL_TEXT, 0, "Race rules");
	text(166, 3, 0.61f, COL_TEXT, 0, label);
	for (int cell = 0; cell <= QP_DONE; ++cell) {
		const DashRect r = quickPanelRect(cell);
		const bool on = quickPanelEnabled(flow, cell);
		const bool focus = panel->focus == cell;
		const float mid = r.x + r.w * 0.5f;
		const u32 fg = on ? COL_TEXT : COL_DIM;
		if (focus) C2D_DrawRectangle(r.x, r.y, 0.3f, r.w, r.h, RED_HI, RED_HI, RED_LO, RED_LO);
		else C2D_DrawRectSolid(r.x, r.y, 0.3f, r.w, r.h, COL_PANEL);
		C2D_DrawRectSolid(r.x, r.y, 0.31f, r.w, 1, focus ? COL_TEXT : GLASS_EDGE);
		quickPanelCaption(flow, cell, label);
		if (cell == QP_FILL || cell == QP_DONE) {
			panelLabel(label, mid, r.y + r.h * 0.5f, r.w - 8, 0.56f, on ? COL_ACCENT : COL_DIM);
			continue;
		}
		if (on) {
			const float side = QP_ARROW_WIDTH;
			C2D_DrawRectSolid(r.x + side, r.y + 3, 0.31f, 1, r.h - 6, GLASS_EDGE);
			C2D_DrawRectSolid(r.x + r.w - side, r.y + 3, 0.31f, 1, r.h - 6, GLASS_EDGE);
			panelLabel("<", r.x + side * 0.5f, r.y + 16, side, 0.65f, COL_ACCENT);
			panelLabel(">", r.x + r.w - side * 0.5f, r.y + 16, side, 0.65f, COL_ACCENT);
		}
		const float width = r.w - 2 * QP_ARROW_WIDTH - 4;
		if (cell < QP_FILL) {
			static const char *const titles[] = {"Laps", "Time", "Weather", "Head start"};
			panelLabel(titles[cell], mid, r.y + 8, width, 0.37f, COL_DIM);
			panelLabel(label, mid, r.y + 22, width, 0.49f, fg);
		} else {
			panelLabel(label, mid, r.y + 16, width, 0.52f, fg);
		}
	}
	text(10, 204, 0.43f, COL_TEXT, 0, "L / R   Switch column");
	text(10, 220, 0.42f, COL_DIM, 0, "Tap a rival to remove");
	drawFade(320.0f);
	if (!g_top) g_fade = fmaxf(0.0f, g_fade - 0.1f);
}

/* The live bar uses the same dead zone, saturation and 8-bit conversion
 * as the race. The Circle Pad is reserved for testing while this is open. */
void dash3dsDrawHandheld(const HandheldPanel *panel, int circleX)
{
	if (!g_open) return;
	static const char *const titles[] = {"Top screen", "Night", "Dead zone", "Pedals"};
	static const char *const labels[][4] = {
		{"400 Fast", "800 Sharp", NULL},
		{"Original", "+", "++"},
		{"Small", "Normal", "Large"},
		{"Instant", "Quick", "Smooth"},
		{"B  Cancel", "X  Reset", "Start  Apply", "Y  Save"}
	};
	beginMenu();
	snprintf(g_title, sizeof g_title, "3DS setup");
	C2D_DrawRectSolid(0, 0, 0.2f, 320, 240, GLASS);
	text(8, 1, 0.61f, COL_TEXT, 0, "3DS setup");
	panelLabel("Apply for now  /  Save to SD", 214, 12, 198, 0.46f, COL_DIM);
	for (int row = HH_SCREEN; row <= HH_ACTIONS; ++row) {
		const int choice = handheldChoice(panel, row);
		if (row != HH_ACTIONS) {
			const DashRect first = handheldRect(row, 0);
			const bool focus = panel->focus == row;
			if (focus) C2D_DrawRectSolid(4, first.y, 0.31f, 3, first.h, COL_ACCENT);
			text(12, first.y + 6, 0.54f, focus ? COL_ACCENT : COL_TEXT, 0, titles[row]);
		}
		for (int col = 0; col < 4 && labels[row][col]; ++col) {
			const DashRect r = handheldRect(row, col);
			const bool off = row == HH_SCREEN && col == 1 && !panel->canWide;
			const bool apply = row == HH_ACTIONS && (col == HH_APPLY || col == HH_SAVE);
			if (col == choice) C2D_DrawRectangle(r.x, r.y, 0.3f, r.w, r.h, RED_HI, RED_HI, RED_LO, RED_LO);
			else C2D_DrawRectSolid(r.x, r.y, 0.3f, r.w, r.h, COL_PANEL);
			C2D_DrawRectSolid(r.x, r.y, 0.31f, r.w, 1, apply ? COL_ACCENT : GLASS_EDGE);
			panelLabel(off ? "Unavailable" : labels[row][col], r.x + r.w * 0.5f, r.y + r.h * 0.5f,
			           r.w - 6, 0.51f, off ? COL_DIM : apply ? COL_ACCENT : COL_TEXT);
		}
	}
	ControlsConfig cfg;
	controlsDefaultConfig(&cfg);
	handheldControls(&panel->draft, &cfg);
	const float dx = 96 * controlsSteerFromPad(circleX, &cfg);
	text(12, 159, 0.47f, COL_DIM, 0, "Circle Pad");
	C2D_DrawRectSolid(114, 165, 0.3f, 200, 6, COL_PANEL);
	C2D_DrawRectSolid(213, 162, 0.31f, 2, 12, COL_DIM);
	if (dx) C2D_DrawRectSolid(214 + fminf(0, dx), 165, 0.32f, fabsf(dx), 6, COL_ACCENT);
	const char *hint = panel->focus == HH_PAD ? "Move the Circle Pad to test the centre" :
	                   panel->focus == HH_PEDALS ? "Adjust how fast trigger pedals engage" :
	                   panel->focus == HH_NIGHT ? "Tap Night on the map to change it in a race" :
	                   "800 adds detail and can lower frame rate";
	panelLabel(panel->saveFailed ? "Save unconfirmed. Press Start to apply for now" : hint,
	           160, 189, 300, 0.47f, panel->saveFailed ? COL_ACCENT : COL_DIM);
	drawFade(320.0f);
	if (!g_top) g_fade = fmaxf(0.0f, g_fade - 0.1f);
}

void dash3dsDrawStereo(const MenusViewLines lines, const AudioStereoUi *ui, const AudioStereoStatus *status)
{
	if (!g_open) return;
	beginMenu();
	C2D_DrawRectSolid(0, 0, 0.2f, 320, 240, GLASS);
	C2D_DrawRectSolid(10, 10, 0.3f, 4, 19, RED_HI);
	text(21, 6, 0.70f, COL_TEXT, 0, lines[0]);
	text(310, 10, 0.47f, COL_DIM, C2D_AlignRight,
	     ui->options ? (status->cdMode ? "START  Done" : "L / R  City") : "START  Resume");
	C2D_Text info;
	if (cacheText(&info, g_text, lines[1])) drawFittedText(&info, 12, 35, 0.58f, 296, COL_ACCENT);
	if (!status->cdMode) {
		for (int i = 0; i < 3; ++i)
			C2D_DrawRectSolid(10 + i * 102, 61, 0.3f, 96, 3, status->station == i ? COL_ACCENT : GLASS_EDGE);
	} else if (status->trackId >= 0) {
		const unsigned duration = audioCdTrackDurationSec((uint8_t)status->trackId);
		C2D_DrawRectSolid(10, 59, 0.3f, 300, 3, GLASS_EDGE);
		if (duration && status->elapsedSec)
			C2D_DrawRectSolid(10, 59, 0.31f, 300.0f * status->elapsedSec / duration, 3, COL_ACCENT);
	}
	unsigned count;
	const AudioStereoKey *keys = audioStereoKeys(status->cdMode, &count);
	for (unsigned i = 0; i < count; ++i) {
		const DashRect r = keys[i].rect;
		bool active = keys[i].row == ui->cursor;
		if (active) {
			C2D_DrawRectangle(r.x, r.y, 0.3f, r.w, r.h, RED_HI, RED_HI, RED_LO, RED_LO);
			C2D_DrawRectSolid(r.x, r.y, 0.31f, r.w, 1, C2D_Color32(0xff, 0xb0, 0xb0, 0xc0));
		} else {
			C2D_DrawRectSolid(r.x, r.y, 0.3f, r.w, r.h, COL_PANEL);
			C2D_DrawRectSolid(r.x, r.y, 0.31f, r.w, 1, GLASS_EDGE);
		}
		C2D_Text labelText;
		const char *caption = keys[i].label;
		if (ui->options && keys[i].button == MENUS_BTN_START) caption = status->cdMode ? "Done" : "Next city";
		if (!cacheText(&labelText, g_text, caption)) continue;
		float w, h, scale = r.h > 40 ? 0.60f : 0.55f;
		C2D_TextGetDimensions(&labelText, scale, scale, &w, &h);
		if (w > r.w - 12) { scale *= (r.w - 12) / w; h *= (r.w - 12) / w; }
		drawParsedText(&labelText, r.x + r.w * 0.5f, r.y + (r.h - h) * 0.5f,
		               scale, keys[i].button == MENUS_BTN_START ? COL_GOOD : COL_TEXT, C2D_AlignCenter);
	}
	drawFade(320.0f);
	if (!g_top) g_fade = fmaxf(0.0f, g_fade - 0.1f);
}

/* ---- HOTFIX-3.1 top-screen title card ---- */
#define TOP_TRANSFER_FLAGS \
	(GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) | \
	GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) | \
	GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO))

C3D_RenderTarget *dash3dsMenuTarget(bool top) { return !g_open ? NULL : top ? g_top : g_bottom; }

bool dash3dsTitleOpen(void)
{
	if (!g_open) return false;
	if (g_top) return true;
	g_top = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, -1);
	if (!g_top) return false;
	C3D_RenderTargetSetOutput(g_top, GFX_TOP, GFX_LEFT, TOP_TRANSFER_FLAGS);
	return true;
}

void dash3dsTitleClose(void)
{
	if (!g_top) return;
	if (!aptShouldClose()) C3D_FrameSync();
	C3D_RenderTargetDelete(g_top);
	g_top = NULL;
}

static void eventLine(const char *s, float x, float y, float scale, float width, u32 colour)
{
	C2D_Text t;
	if (cacheMenuRow(&t, g_text, s)) drawFittedText(&t, x, y, scale, width, colour);
}

static void courseSketch(const MenusEventPreview *p, float y)
{
	const MenusMap map = p->map;
	const float x0 = 31.0f, y0 = y + 8.0f, scale = 78.0f / 255.0f;
	C2D_DrawRectSolid(18, y + 1, 0.33f, 104, 109, C2D_Color32(0x07, 0x11, 0x20, 0xa8));
	for (unsigned i = 0; i < map.count; i++) {
		const unsigned j = i + 1 < map.count ? i + 1 : 0;
		const uint8_t *a = map.xy + i * 2, *b = map.xy + j * 2;
		if (a[0] == b[0] && a[1] == b[1]) continue;
		const u32 colour = i == 0 ? COL_ACCENT : COL_TEXT;
		C2D_DrawLine(x0 + scale * a[0], y0 + scale * a[1], colour,
		             x0 + scale * b[0], y0 + scale * b[1], colour, 2.0f, 0.46f);
	}
	const float sx = x0 + scale * map.xy[0], sy = y0 + scale * map.xy[1];
	C2D_DrawCircleSolid(sx, sy, 0.47f, 4.2f, COL_BG);
	C2D_DrawCircleSolid(sx, sy, 0.48f, 2.8f, COL_ACCENT);
	C2D_Text distance;
	if (cacheMenuRow(&distance, g_text, p->distance))
		drawParsedText(&distance, 70, y + 90, 0.49f, COL_TEXT, C2D_AlignCenter);
}

static void eventPreview(const MenusEventPreview *p, float bottom)
{
	if (p->map.xy && bottom >= 164) {
		const float y = bottom - 111;
		glass(14, y, 372, 111);
		C2D_DrawRectSolid(14, y, 0.32f, 4, 111, RED_HI);
		courseSketch(p, y);
		eventLine(p->event, 135, y + 6, 0.48f, 240, COL_DIM);
		eventLine(p->course, 134, y + 22, 0.76f, 241, COL_TEXT);
		eventLine(p->details, 135, y + 47, 0.48f, 240, COL_DIM);
		C2D_DrawRectSolid(135, y + 65, 0.33f, 238, 1, GLASS_EDGE);
		eventLine(p->goal, 135, y + 72, 0.47f, 80, COL_ACCENT);
		eventLine(p->value, 221, y + 69, 0.63f, 152, COL_TEXT);
		if (*p->record) eventLine(p->record, 135, y + 91, 0.47f, 238, COL_DIM);
		return;
	}
	const float y = bottom - 80;
	glass(14, y, 372, 80);
	C2D_DrawRectSolid(14, y, 0.32f, 4, 80, RED_HI);
	C2D_DrawRectSolid(250, y + 9, 0.32f, 1, 62, GLASS_EDGE);
	eventLine(p->event, 29, y + 7, 0.47f, 210, COL_DIM);
	eventLine(p->course, 28, y + 25, 0.80f, 211, COL_TEXT);
	eventLine(p->details, 29, y + 56, 0.48f, 210, COL_DIM);
	eventLine(p->goal, 263, y + 7, 0.47f, 113, COL_ACCENT);
	eventLine(p->value, 262, y + 25, 0.72f, 114, COL_TEXT);
	if (*p->record) eventLine(p->record, 263, y + 56, 0.44f, 113, COL_DIM);
}

/* Night city: gradient sky, a slowly scrolling skyline, a road to the horizon with moving centre dashes. Call inside
 * C3D_FrameBegin/End after dash3dsDrawMenu (it shares the text buffer and the C2D state that call set). */
void dash3dsDrawTitle(unsigned frame, const char *status, const MenusEventPreview *preview)
{
	if (!g_open || !g_top) return;
	const float W = 400.0f, H = 240.0f, HOR = 150.0f, VX = 260.0f;
	begin(g_top, MENU_BG);
	if (drawBackground(1, 0)) {
		/* readability gradient, then a glass description panel and the one-line status */
		C2D_DrawRectangle(0, 120, 0.07f, W, 120, C2D_Color32(0, 0, 0, 0), C2D_Color32(0, 0, 0, 0),
		                  C2D_Color32(0, 0, 0, 0xc0), C2D_Color32(0, 0, 0, 0xc0));
		const bool logoArt = !strcmp(g_bgName, "PIC_MSR_LOGO") || !strcmp(g_bgName, "PIC_SEGA") ||
		                     !strcmp(g_bgName, "PIC_KUDOS_SCREEN") || !strcmp(g_bgName, "PIC_ADX") ||
		                     !strcmp(g_bgName, "PIC_BIZARRE");
		C2D_Text plate;
		if (!logoArt && g_title[0] && cacheMenuRow(&plate, g_text, g_title)) {
			float tw, th;
			C2D_TextGetDimensions(&plate, 0.8f, 0.8f, &tw, &th);
			C2D_DrawRectSolid(0, 14, 0.3f, fminf(tw, 330.0f) + 56.0f, 30, GLASS);
			C2D_DrawRectSolid(0, 14, 0.31f, fminf(tw, 330.0f) + 56.0f, 1, GLASS_EDGE);
			C2D_DrawRectSolid(14, 19, 0.32f, 5, 20, RED_HI);
			drawFittedText(&plate, 30, 14 + (30 - th) * 0.5f, 0.8f, 330, COL_TEXT);
		}
		float y = 232.0f;
		C2D_Text parsedArt;
		if (status && *status && cacheMenuRow(&parsedArt, g_text, status)) {
			y -= 26.0f;
			glass(14, y, 372, 24);
			C2D_DrawRectSolid(14, y, 0.32f, 4, 24, RED_HI);
			drawFittedText(&parsedArt, 26, y + 3, 0.56f, 350, COL_TEXT);
		}
		if (g_helpLines > 0) {
			const float h = 12.0f + 17.0f * (float)g_helpLines;
			y -= h + 6.0f;
			glass(14, y, 372, h);
			for (int i = 0; i < g_helpLines; i++) {
				C2D_Text helpRow;
				if (cacheMenuRow(&helpRow, g_text, g_help[i]))
					drawParsedText(&helpRow, 24, y + 6.0f + 17.0f * (float)i, 0.5f, COL_TEXT, 0);
			}
		}
		if (preview && y >= 140) eventPreview(preview, y - 6);
		drawFade(400.0f);
		g_fade = fmaxf(0.0f, g_fade - 0.1f);
		return;
	}
	C2D_DrawRectangle(0, 0, 0.1f, W, HOR, MENU_BG, C2D_Color32(0x0e, 0x20, 0x31, 0xff),
	                  C2D_Color32(0x18, 0x31, 0x43, 0xff), C2D_Color32(0x46, 0x3a, 0x4b, 0xff));
	/* skyline: 2 layers, deterministic heights, drifting left (far 1 px / 8 frames, near 1 px / 3 frames) */
	for (int layer = 0; layer < 2; layer++) {
		float speed = layer ? 1.0f / 3.0f : 1.0f / 8.0f, bw = layer ? 26.0f : 18.0f;
		u32 col = layer ? C2D_Color32(0x12, 0x14, 0x22, 0xff) : C2D_Color32(0x1c, 0x1c, 0x30, 0xff);
		float off = fmodf((float)frame * speed, bw);
		unsigned base = (unsigned)((float)frame * speed / bw);
		for (int i = -1; i < (int)(W / bw) + 2; i++) {
			unsigned h = (base + (unsigned)(i + 1)) * 2654435761u ^ (layer ? 0x9e37u : 0x51edu);
			float bh = (layer ? 22.0f : 34.0f) + (float)((h >> 8) % (layer ? 40u : 52u));
			float x = (float)i * bw - off;
			C2D_DrawRectSolid(x, HOR - bh, 0.2f, bw - 2.0f, bh, col);
			if (layer && ((h >> 3) & 3u) == 0)          /* a few lit windows */
				C2D_DrawRectSolid(x + 6.0f, HOR - bh + 8.0f, 0.25f, 4.0f, 3.0f, C2D_Color32(0xff, 0xd8, 0x80, 0xff));
		}
	}
	/* road */
	C2D_DrawRectSolid(0, HOR, 0.2f, W, H - HOR, C2D_Color32(0x0c, 0x0e, 0x14, 0xff));
	C2D_DrawTriangle(VX - 6.0f, HOR, C2D_Color32(0x30, 0x33, 0x3c, 0xff), VX + 6.0f, HOR, C2D_Color32(0x30, 0x33, 0x3c, 0xff),
	                 -60.0f, H, C2D_Color32(0x24, 0x27, 0x30, 0xff), 0.3f);
	C2D_DrawTriangle(VX + 6.0f, HOR, C2D_Color32(0x30, 0x33, 0x3c, 0xff), W + 60.0f, H, C2D_Color32(0x24, 0x27, 0x30, 0xff),
	                 -60.0f, H, C2D_Color32(0x24, 0x27, 0x30, 0xff), 0.3f);
	/* centre dashes: perspective z = 1/u, moving toward the viewer */
	float phase = fmodf((float)frame / 90.0f, 1.0f);
	for (int k = 0; k < 8; k++) {
		float u0 = ((float)k + phase) / 8.0f, u1 = u0 + 0.05f;
		float y0 = HOR + (H - HOR) * u0 * u0, y1 = HOR + (H - HOR) * fminf(u1 * u1, 1.0f);
		float w0 = 1.0f + 5.0f * u0;
		if (y1 > y0) C2D_DrawRectSolid(VX - w0 * 0.5f, y0, 0.35f, w0, y1 - y0, COL_ACCENT);
	}
	C2D_DrawRectSolid(28, 30, 0.4f, 4, 65, COL_ACCENT);
	label(44, 28, 0.72f, COL_ACCENT, 0, LABEL_METROPOLIS);
	C2D_Text title;
	if (g_labelText) drawFittedText(&g_labels[LABEL_STREET_RACER], 44, 51, 1.42f, 328, COL_TEXT);
	else if (cacheText(&title, g_text, LABEL_TEXT[LABEL_STREET_RACER]))
		drawFittedText(&title, 44, 51, 1.42f, 328, COL_TEXT);
	C2D_Text parsedStatus;
	if (status && *status && cacheMenuRow(&parsedStatus, g_text, status)) {
		C2D_DrawRectSolid(28, 208, 0.4f, 344, 22, C2D_Color32(0x09, 0x12, 0x1b, 0xe8));
		drawFittedText(&parsedStatus, 39, 211, 0.54f, 322, COL_TEXT);
	}
}
#endif
