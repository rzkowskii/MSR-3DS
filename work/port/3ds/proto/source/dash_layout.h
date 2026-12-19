/* dash_layout.h: bottom-screen dashboard geometry (step UX1). Pure C, host-tested (tools/test_dash_layout.c).
 * Port UI, not a retail replica: the retail HUD layout (PANELS 0x8c0805be) is not decoded (lane 5.1 open item).
 * Screen: 320x240, origin top-left, matching the 3DS touch coordinates. */
#ifndef MSR_DASH_LAYOUT_H
#define MSR_DASH_LAYOUT_H

#include <stdbool.h>
#include <stdint.h>
#include "menus_view.h"

#define DASH_W 320
#define DASH_H 240
/* Queue V13: minimum touch target width and height in bottom-screen pixels. */
#define DASH_MIN_TOUCH_PX 24.0f

typedef struct { float x, y, w, h; } DashRect;

/* Recent frame intervals, independent of the lower screen refresh rate. */
enum { DASH_HISTORY = 32 };
typedef struct { float ms[DASH_HISTORY]; unsigned count, next; } DashTrace;
void dashTraceFrame(DashTrace *trace, float ms);
float dashTraceRate(const DashTrace *trace);
/* Oldest first. Four decimal digits and a separator per interval. */
enum { DASH_TRACE_TEXT = 5 * DASH_HISTORY + 1 };
void dashTraceText(const DashTrace *trace, char out[DASH_TRACE_TEXT]);
DashRect dashMarkRect(void);
bool dashMarkHit(int tx, int ty);

/* Track map: world (x, z) fitted into a rect. With +z up, +x is left. */
typedef struct { float scale, offX, offY, minX, minZ; DashRect box; bool valid; } DashMap;
bool dashMapFit(DashMap *m, const float *xz, unsigned count, unsigned stride, DashRect box, float pad);
/* Retail SCALE MAP (0x8c049954, 0x8c049aac, settings+0x3320): false = fixed 0.15 px/m cap (scaled to box/75),
 * true = fill box up to 0.50 px/m cap; always bounded by box fit so points never leave box. */
bool dashMapFitScaled(DashMap *m, const float *xz, unsigned count, unsigned stride, DashRect box, float pad, bool scaleMap);
void dashMapProject(const DashMap *m, float x, float z, float *sx, float *sy);
/* At 2x, return the matching marker projection and crop in cached-map pixels. */
bool dashMapFocus(const DashMap *base, float x, float z, DashMap *view, DashRect *crop);
/* Projected rival in the map panel. Offscreen rivals point toward the nearest edge at 2x. */
typedef struct { float x, y; int dx, dy; } DashRivalMarker;
bool dashRivalMarker(DashRect box, float x, float y, bool zoom, DashRivalMarker *out);
/* Spread only off-screen arrows, then put the zoom hint clear of all six cars.
 * Return an empty rectangle if no corner is free. */
DashRect dashMapArrange(DashRect box, float playerX, float playerY, DashRivalMarker *markers, unsigned count);
/* Short CARS.INI identifiers, with spaces between words. Empty means use the numbered slot. */
enum { DASH_RIVAL_NAME = 16 };
void dashRivalName(const char *ident, char out[DASH_RIVAL_NAME]);

typedef enum {
    DASH_BTN_PAUSE, DASH_BTN_RESTART, DASH_BTN_CAMERA, DASH_BTN_GEARBOX, DASH_BTN_SOUND, DASH_BTN_DEBUG, DASH_BTN_NIGHT, DASH_BTN_LIVE,
    DASH_BTN_COUNT, DASH_BTN_NONE = -1
} DashButton;
DashRect dashButtonRect(DashButton b);
DashButton dashHitButton(int tx, int ty);

/* Frontend touch list: rows of DASH_ROW_H from DASH_LIST_TOP. Returns the row index under (tx,ty), or -1. */
#define DASH_LIST_TOP 28
#define DASH_ROW_H 30
#define DASH_LIST_ROWS 6
int dashListHit(int tx, int ty, int rows);
/* First visible row so `selected` stays on screen with `visible` rows. */
int dashListScroll(int selected, int count, int visible);

/* The touch viewport centers on the cursor. Item indices are relative to
 * the complete input list, including any rows outside that viewport. */
#define DASH_MENU_MAX 30
typedef struct { int line; bool item, enabled; int itemIndex; DashRect r; } DashMenuRow;
typedef struct {
    DashMenuRow row[DASH_MENU_MAX];
    int count, items, cursorItem;
    DashRect scrollUp, scrollDown, back, stereo, quick, handheld;
    int helpFrom, helpTo;   /* native layout: view lines [helpFrom, helpTo) are description text for the top screen */
} DashMenuLayout;
/* Discard touch targets when the displayed page or selection changes. */
void dashMenuInvalidate(DashMenuLayout *layout);
enum { DASH_MENU_NONE = -1, DASH_MENU_UP = -2, DASH_MENU_DOWN = -3, DASH_MENU_BACK = -4, DASH_MENU_STEREO = -5, DASH_MENU_QUICK = -6,
       DASH_MENU_HANDHELD = -7 };
void dashMenuLayout(DashMenuLayout *out, const char (*lines)[MENUS_VIEW_COLS + 1], int nlines);
/* 3DS-native variant: larger touch rows (up to 32 px), a Back button area at the bottom, and the description text
 * after the list left out of the bottom screen (see helpFrom/helpTo) so it can fill the top screen. */
void dashMenuLayoutNative(DashMenuLayout *out, const char (*lines)[MENUS_VIEW_COLS + 1], int nlines);
/* Item index under (tx,ty), or one of the negative values above. */
int dashMenuHit(const DashMenuLayout *l, int tx, int ty);

/* Debug console button row (text console, 8x8 cells, row 30 = y 232..239): "[CITY] [ROUTE] [REPORT] [DASH]". */
typedef enum { DASH_DBG_CITY, DASH_DBG_ROUTE, DASH_DBG_REPORT, DASH_DBG_DASH, DASH_DBG_NONE = -1 } DashDebugButton;
DashDebugButton dashDebugHit(int tx, int ty);
#define DASH_DEBUG_ROW_TEXT "[CITY]  [ROUTE]  [REPORT]   [DASH]"

/* Rev bar fill 0..1 from rpm, idle and max revs (0 when max <= idle or values are not finite). */
float dashRevFraction(float rpm, float idle, float maxRevs);
/* "M:SS.mmm" (or "--:--.---" for negative / no time). out >= 12 bytes. */
void dashFormatTime(int32_t ms, char *out, unsigned size);
/* "+S.mmm" / "-S.mmm" split delta (current - target). */
void dashFormatDelta(int32_t ms, char *out, unsigned size);
/* Gear label: R, N, 1.. */
void dashFormatGear(int32_t gear, char *out, unsigned size);
/* Sort car indices 0..count-1 into order[] by 1-based rank (0 or negative ranks placed after ranked cars). */
void dashSortStandings(int *order, const int *rank, unsigned count);

#endif
