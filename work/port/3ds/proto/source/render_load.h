#ifndef MSR_RENDER_LOAD_H
#define MSR_RENDER_LOAD_H
/* Race loading: the cancel poll, the load step results and the loading screen on the bottom screen. */
#include <3ds.h>
#include <stdbool.h>

/* How a load step ended. raceSession turns CANCELLED into goto loadCancelled and ERROR (with *error set) into
 * goto cleanup. */
typedef enum { RACE_LOAD_OK, RACE_LOAD_ERROR, RACE_LOAD_CANCELLED } RaceLoadStatus;

typedef struct {
	bool playerEnabled, armed, cancelled;
	bool touchVisible, touchArmed;
	u64 lastPoll;
} RaceLoadControl;

/* False when the app is closing or the player cancelled. */
bool pollRaceLoad(RaceLoadControl *load);
/* pollRaceLoad as a progress callback of the file loaders; also feeds the watchdog. */
bool continueRaceLoad(void *context);

typedef enum {
	LOAD_VIEW_CIRCUIT, LOAD_VIEW_GEOMETRY, LOAD_VIEW_CITY_TEXTURES, LOAD_VIEW_CAR_TEXTURES,
	LOAD_VIEW_GRAPHICS, LOAD_VIEW_RACE, LOAD_VIEW_READY
} RaceLoadStage;

typedef struct {
	const char *circuit, *name;
	RaceLoadControl *input;
	RaceLoadStage stage;
	u64 lastDraw, drawTicks;
	unsigned draws;
} RaceLoadView;

/* Draws the loading screen, at most four times a second within one stage. */
void drawRaceLoad(RaceLoadView *view, RaceLoadStage stage, u32 entries);

/* The text console of the bottom screen, set once at boot. This module is its only holder. */
void renderLoadSetConsole(const PrintConsole *console);
/* Writes the console's framebuffer back to memory. False when the console is not what the screen shows. */
bool flushBottomConsole(void);

#endif
