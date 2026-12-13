#ifndef MSR_MENUS_3DS_H
#define MSR_MENUS_3DS_H
/* 3DS glue for the frontend flow: loads <root>frontend.msrfe from the SD card, maps
 * hidKeysDown() to MENUS_BTN_*, prints the text view on the bottom-screen console
 * (consoleInit(GFX_BOTTOM, ...) must already be active) and probes per-circuit packs.
 * Integration with main.c: see qa/MENUS.md. */
#include <stdbool.h>
#include <stdint.h>
#include "menus_view.h"
#include "quick_race.h"

typedef enum { MENUS_CATALOG_LOADED, MENUS_CATALOG_ABSENT, MENUS_CATALOG_UNUSABLE } MenusCatalogStatus;
typedef struct {
	MenusCatalogStatus status;
	const char *error;
} MenusCatalogLoad;

/* Loads the catalog. An absent or unusable catalog leaves `pack` empty. */
MenusCatalogLoad menus3dsLoadPack(MenusPack *pack, const char *root);
/* Initialises `flow` with an SD probe for <root><circuit dir>manifest.txt. `root` must stay valid. */
void menus3dsInit(MenusFlow *flow, const MenusPack *pack, const char *root);
/* The EXHIBITION plan the garage button built (event_exhibition.h); valid while launch.exhibition is set. */
const QrDemoPlan *menus3dsExhibitionPlan(void);
unsigned menus3dsButtons(uint32_t keysDown);
const char *menus3dsInputHint(MenusState state);
const char *menus3dsBackLabel(MenusState state);
/* Renders with cached availability for the circuit list and pre-race status. */
void menus3dsRender(const MenusFlow *flow, MenusViewLines out);
/* Requests a cache refresh on the rendering thread after applet resume. */
void menus3dsInvalidateDisplayProbes(void);
/* Original art and page title for `state` on the touch screens; call before dash3dsDrawMenu outside menus3dsRun
 * (race pause and results pages drawn from main.c). */
void menus3dsApplyPageStyle(MenusState state);
/* Race load: reads the pause page art now, so the first pause does not stall the frame on the SD card. True when resident. */
bool menus3dsPrefetchPauseBackground(void);
/* Prints the view when it changed since the last call (force = always). */
void menus3dsDraw(const MenusFlow *flow, bool force);
/* Runs frontend frames until an action other than NONE. A nonnegative benchmarkRace
 * drives the existing Chapter menus from BOOT. Use -1 for controller and touch input.
 * onStart, when provided, observes an accepted Start before the loading view is drawn.
 * A nonzero returnedChapterSession identifies a completed race returning to the event list. */
MenusAction menus3dsRun(MenusFlow *flow, int benchmarkRace, void (*onStart)(const MenusLaunch *, int),
                        void (*onSave)(MenusAction), unsigned returnedChapterSession);
/* One frame while the race is paused (flow->state == PAUSE or CONFIRM): steps the flow with
 * `keysDown` and redraws. Returns RESUME / RESTART_RACE / QUIT_RACE or NONE. */
MenusAction menus3dsPauseFrame(MenusFlow *flow, uint32_t keysDown);

/* UX1 touch frontend. When false (default for automated runs) menus3dsDraw prints the console view; when true the
 * console print is skipped (the citro2d dashboard draws the page). */
void menus3dsSetConsole(bool on);
/* Touch on frontend row `item` of a dash layout: a tap on the selected row is A, any other row moves the cursor there
 * (one UP/DOWN step per row). Returns the action of the last step. */
MenusAction menus3dsTouchItem(MenusFlow *flow, int item, int cursorItem);
/* Use the citro2d touch list in menus3dsRun (interactive runs only; it initialises Citro3D for the frontend). */
void menus3dsSetTouchUi(bool on);
/* Ignore the Back press that cancelled loading until it is released. */
void menus3dsAwaitBackRelease(void);

#endif
