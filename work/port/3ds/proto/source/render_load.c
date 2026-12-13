/* render_load.c: see render_load.h. */
#ifdef __3DS__
#include "render_load.h"
#include "diag.h"
#include "load_view.h"
#include <stdio.h>
#include <string.h>

static const PrintConsole *bottomConsole;

void renderLoadSetConsole(const PrintConsole *console)
{
	bottomConsole = console;
}

bool pollRaceLoad(RaceLoadControl *load)
{
	if (aptShouldClose() || load->cancelled) return false;
	if (!load->playerEnabled) return true;
	const u64 now = svcGetSystemTick();
	if (now - load->lastPoll < SYSCLOCK_ARM11 / 30 || !aptIsActive()) return true;
	load->lastPoll = now;
	hidScanInput();
	const u32 held = hidKeysHeld();
	if (!(held & KEY_B)) load->armed = true;
	else if (load->armed) load->cancelled = true;
	/* A tap used to confirm Start may still be held when loading begins. */
	if (!(held & KEY_TOUCH)) load->touchArmed = true;
	else if (load->touchArmed) {
		load->touchArmed = false;
		touchPosition touch;
		hidTouchRead(&touch);
		if (load->touchVisible && touch.px >= 16 && touch.px < 192 && touch.py >= 168 && touch.py < 192)
			load->cancelled = true;
	}
	return !load->cancelled;
}

bool continueRaceLoad(void *context)
{
	if (!pollRaceLoad(context)) return false;
	diagProgress();
	return true;
}

bool flushBottomConsole(void)
{
	u16 width=0, height=0;
	u8 *buffer = gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, &width, &height);
	const PrintConsole *console = bottomConsole;
	u32 bytes = (u32)width * height * gspGetBytesPerPixel(gfxGetScreenFormat(GFX_BOTTOM));
	return console && console->consoleInitialised && buffer && (const void *)console->frameBuffer == buffer && bytes &&
	       R_SUCCEEDED(GSPGPU_FlushDataCache(buffer, bytes));
}

void drawRaceLoad(RaceLoadView *view, RaceLoadStage stage, u32 entries)
{
	if (!view->circuit || aptShouldClose()) return;
	const u64 now = svcGetSystemTick();
	if (view->draws && stage == view->stage && now - view->lastDraw < SYSCLOCK_ARM11 / 4) return;
	if (!aptIsActive()) return;
	const PrintConsole *console = bottomConsole;
	if (!console || !console->consoleInitialised || !console->frameBuffer ||
	    (const void *)console->frameBuffer != gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, NULL, NULL)) {
		view->circuit = NULL;
		view->input->touchVisible = false;
		return;
	}
	static const char *const stageLabels[] = {
		[LOAD_VIEW_CIRCUIT] = "Checking circuit",
		[LOAD_VIEW_GEOMETRY] = "Loading geometry",
		[LOAD_VIEW_CITY_TEXTURES] = "City textures",
		[LOAD_VIEW_CAR_TEXTURES] = "Car textures",
		[LOAD_VIEW_GRAPHICS] = "Preparing graphics",
		[LOAD_VIEW_RACE] = "Setting up the race",
		[LOAD_VIEW_READY] = "Ready to start",
	};
	char detail[37] = "";
	if (stage == LOAD_VIEW_CITY_TEXTURES || stage == LOAD_VIEW_CAR_TEXTURES)
		snprintf(detail, sizeof detail, "Texture entries processed: %lu", (unsigned long)entries);
	/* Native software view first (art + progress bar); the console text below is the fallback. */
	if (loadViewDraw("sdmc:/3ds/msr3ds/", view->circuit, view->name, stageLabels[stage], (int)stage, detail, true)) {
		if (stage == LOAD_VIEW_READY) loadViewRelease();
		view->input->touchVisible = flushBottomConsole();
		if (!view->input->touchVisible) view->circuit = NULL;
	} else {
	if (!view->draws) {
		printf("\x1b[3;3H\x1b[33mLOADING RACE\x1b[0m\x1b[6;3H%.36s", view->circuit);
		if (view->name && strcmp(view->name, view->circuit)) printf("\x1b[8;3H%.36s", view->name);
		printf("\x1b[23;3H[ Tap or B to cancel ]");
	}
	printf("\x1b[13;3H\x1b[36m%-36.36s\x1b[0m\x1b[16;3H%-36.36s", stageLabels[stage], detail);
	fflush(stdout);
	view->input->touchVisible = flushBottomConsole();
	if (!view->input->touchVisible) view->circuit = NULL;
	}
	view->stage = stage;
	view->lastDraw = svcGetSystemTick();
	view->drawTicks += view->lastDraw - now;
	view->draws++;
}
#endif
