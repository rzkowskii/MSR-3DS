#ifndef MSR_MENUS_FE_DRAW_H
#define MSR_MENUS_FE_DRAW_H
/* One frame of an original frontend page, from the frontend pack. Pure C: it only calls FeGfx, so
 * the same code drives citro2d (menus_fe.c) and the Mac picture tool (tools/fe_render.c).
 *
 * Canvas to screens (docs/DECISIONS.md D12, docs/TOLERANCES.md "HUD and menus"):
 *  - top, 400x240: the whole page at half size. A widget in the left half keeps its distance to the
 *    left edge, one right of x 400 to the right edge, the rest to the centre; y is y/2. The
 *    backdrop is the 400 wide cut of the picture. The hint strip is not drawn here.
 *  - bottom, 320x240: the page's buttons at 1:1 (so the fonts are their own size), centred, each
 *    with a touch box one row high; the hint strip at 1:1 in the bottom right corner. */
#include <stdbool.h>
#include <stdint.h>
#include "citytime.h"
#include "menus_fe_pack.h"

enum { FE_TOP, FE_BOTTOM };

typedef struct {
	void *ctx;
	void (*backdrop)(void *ctx, int screen, int id, uint32_t rgba);
	/* flat rectangle, 0xRRGGBBAA */
	void (*rect)(void *ctx, int screen, float x, float y, float w, float h, uint32_t rgba);
	/* flat quadrilateral, corners in order round the shape (the clock hands and ticks) */
	void (*quad)(void *ctx, int screen, const float xy[8], uint32_t rgba);
	/* part of a texture page, texel colour and alpha multiplied by rgba; a negative height means
	 * upside down, with y the top of the covered rectangle */
	void (*image)(void *ctx, int screen, int page, int sx, int sy, int sw, int sh,
	              float x, float y, float w, float h, uint32_t rgba);
	/* optional: every string drawn, at its anchor on screen (tests and the log) */
	void (*text)(void *ctx, int screen, float x, float y, const char *s);
} FeGfx;

typedef struct {
	const FePage *page;
	int focus;               /* focused button */
	uint32_t enabled;        /* bit per button */
	unsigned tick;           /* 60 Hz ticks since the page was entered */
	bool clocks, bigClock;   /* carried from page to page (see feFrameFlags) */
	uint32_t hintMask;       /* bit per icon sprite 58..65 whose action the port has (bit = sprite - 58) */
	CityDate now;            /* console clock */
	int32_t homeGmt;
	uint32_t *rand;          /* the original's generator state, advanced by the focus highlight */
	bool canvas;             /* picture tool only: everything 1:1 in the original's 640x480 (screen FE_TOP) */
	bool noHint;             /* the page lies under a message box */
	uint32_t conds;          /* bit per FE_COND_* that holds */
	const char *value[128];  /* live value of each token letter; NULL or "" leaves its string out */
} FeFrame;

/* Applies a page's clock settings to the carried flags. */
void feFrameFlags(const FePage *page, bool *clocks, bool *bigClock);
void feDrawPage(const FePack *p, const FeFrame *f, const FeGfx *g, int screen);
/* Bottom screen touch: the button under (x, y), or -1. */
int feTouchButton(const FePage *page, int x, int y);

#endif
