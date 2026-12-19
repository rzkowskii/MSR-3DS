#ifndef MSR_MENUS_VIEW_H
#define MSR_MENUS_VIEW_H
/* Shared frontend rows for the proportional touch UI and the 40-column console. */
#include "menus_flow.h"

#define MENUS_VIEW_ROWS 30
#define MENUS_VIEW_COLS 72
#define MENUS_CONSOLE_COLS 40
/* Two recovery instructions plus a 255-byte SD path in 38-column fragments. */
#define MENUS_PACK_PATH_ROWS 7
#define MENUS_PACK_NOTICE_ROWS (2 + MENUS_PACK_PATH_ROWS)
/* Rows a selection page gives the reason a drive was refused (up to 127 bytes, word-wrapped). */
#define MENUS_LOAD_NOTICE_ROWS 5

typedef char MenusViewLines[MENUS_VIEW_ROWS][MENUS_VIEW_COLS + 1];

typedef struct {
	char event[56], course[72], details[64];
	char goal[24], value[32], record[40], distance[24];
	MenusMap map;
} MenusEventPreview;

/* Title above the loading message. Use the confirmed launch, without opening the circuit pack. */
void menusViewLoadingTitle(const MenusFlow *flow, char *out, int size);

/* Top screen for events, areas, circuits and race setup. Reads only the in-memory catalog and current profile. */
bool menusViewEventPreview(const MenusFlow *flow, MenusEventPreview *preview);

/* Fills every row with NUL-terminated text.
 * Returns the number of non-empty rows. */
int menusViewRender(const MenusFlow *flow, MenusViewLines out);
/* Display elapsed times while the result is being committed. */
void menusViewSavingResult(const MenusFlow *flow, MenusViewLines out);
/* Same rows with a view-only availability probe. */
int menusViewRenderWithProbe(const MenusFlow *flow, MenusViewLines out, MenusPackProbe probe, void *user);
/* Copies a help-text record into `out`, turning [CR] into spaces and dropping other
 * [TAG] markup and '*' emphasis markers. */
void menusViewPlainText(const char *src, char *out, int size);

#endif
