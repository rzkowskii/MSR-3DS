/* dash_3ds.h: citro2d bottom-screen dashboard, touch menus and the top lap clock (step UX1). 3DS only.
 * Geometry and hit-testing live in dash_layout.[ch] (host-tested). Text uses the console's system font (C2D). */
#ifndef MSR_DASH_3DS_H
#define MSR_DASH_3DS_H
#ifdef __3DS__
#include <3ds.h>
#include <citro3d.h>
#include <stdbool.h>
#include "dash_layout.h"
#include "quick_panel.h"
#include "handheld.h"
#include "audio_stereo_ui.h"
#include "menus_view.h"
#include "route.h"
#include "hud_compose.h"

#define DASH_MAX_OPPONENTS 8

typedef struct {
    float speed;              /* in display units */
    bool metric;
    int32_t gear;
    float rpm, idleRpm, maxRevs;
    unsigned stage, stages;  /* One-based circuit position in a series. */
    unsigned lap, laps;       /* lap = current lap number (0 untimed); laps 0 = unknown */
    int32_t currentMs, lastMs, bestMs; /* <0 = none */
    int32_t split1Ms, split2Ms;        /* <0 = none; current or last lap sector times (V13/D15) */
    unsigned lapHistoryCount;
    unsigned lapHistoryFirst;          /* 1-based lap number of lapHistoryMs[0] */
    int32_t lapHistoryMs[4];           /* up to 4 most recent completed lap times */
    unsigned standingsCount;           /* >1 when opponents are present */
    int standingsOrder[DASH_MAX_OPPONENTS + 1]; /* car indices 1st..Nth (0 = player) */
    const char *standingCar[DASH_MAX_OPPONENTS + 1]; /* indexed by race car, not current rank */
    unsigned oppCar[DASH_MAX_OPPONENTS]; /* car index for each live map marker */
    bool remainingClock;      /* currentMs is the event clock */
    bool deltaValid;
    const char *deltaLabel;   /* NULL uses the standard TARGET label. */
    int32_t deltaMs;          /* current split - target split */
    int countdown;            /* >0 digit, 0 none */
    const char *phase;        /* "RACING", "COUNTDOWN", ... */
    const char *circuit;      /* catalog identifier for an untimed drive */
    const char *objective;    /* event objective, one line */
    char kudos[40];
    bool mapHidden, nightPanel, marked;
    const DashTrace *trace;    /* tap the timing panel for live inputs and frame history */
    uint8_t steer, throttle, brake;
    unsigned nightLift;
    bool playerValid;
    float playerX, playerZ, playerYaw;
    unsigned opponents;
    float oppX[DASH_MAX_OPPONENTS], oppZ[DASH_MAX_OPPONENTS];
    bool soundOn, soundAvailable, gearboxAvailable, manual, handbrake;
    const char *cameraName;
    const char *soundNotice;  /* NULL, or why there is no sound (shown under the header in red) */
    HudState hud;             /* original race HUD state from hudRaceFill (event part only) */
    bool hudCovered;          /* hudRaceFill: the original HUD of this mode is ported */
    bool demoMode;            /* V15: attract demo in-race overlay (0x8c078bd4) */
    float demoElapsedSec;
    int flybyHour, flybyMinute;
    bool flybyClockValid;     /* pre-race flyby local city clock (0x8c0740c4) */
} DashData;

/* Needs Citro3D initialised. Creates the colour-only RGBA8 bottom render target. */
bool dash3dsOpen(void);
void dash3dsClose(void);
/* The backdrop reader thread (and any staged read) is stopped and joined: when the page changes again, before the card is
 * written (a save commit), and at close / APT suspend / sleep / exit.  The next frame starts the read again. */
void dash3dsStopReader(void);
/* One-frame status before a load or save. Join the reader and show it at full brightness without reading more art. */
void dash3dsPrepareBanner(const char *title);
/* Both screens one flat menu colour: the first frame of a menus session and the first after a race, while the first page is
 * still being read (the screens would otherwise keep the intro's or the race's last frame and a black console). */
void dash3dsDrawHold(void);
bool dash3dsReady(void);
/* Pack root holding the original HUD files (hud_fonts.bin, hud_page*.texf from tools/prepare_hud_pack.py).
 * Call after dash3dsOpen, at race load. Without them the top screen keeps the port's own lap clock. */
void dash3dsSetHudDir(const char *dir);
/* Set the static route before drawing frames. */
void dash3dsSetMap(const RoutePoint *points, unsigned count);
void dash3dsSetMapScaled(const RoutePoint *points, unsigned count, bool scaleMap);
/* Rebuild the cached background on the next dashboard frame after applet resume. */
void dash3dsInvalidateMap(void);
void dash3dsMapTap(int x, int y);
void dash3dsMapDrawCounts(unsigned *cached, unsigned *lines);
/* Inside C3D_FrameBegin/End, after the 3D draws. top may be NULL (no clock). Leaves C2D GPU state bound: the caller
 * must restore its own program/attributes/fragment state before the next 3D draw. */
void dash3dsDrawRace(C3D_RenderTarget *top, const DashData *d, bool refreshBottom);
/* Frontend page (menus_view rows) as touch rows on the bottom screen; fills *layout for dashMenuHit. */
void dash3dsDrawMenu(const MenusViewLines lines, DashMenuLayout *layout, const char *footer, const char *backLabel);
void dash3dsDrawSettings(const MenusViewLines lines, DashMenuLayout *layout, const char *backLabel, bool saved);
void dash3dsDrawHandheld(const HandheldPanel *panel, int circleX);
void dash3dsDrawQuickSetup(const MenusViewLines lines, DashMenuLayout *layout, const char *backLabel);
void dash3dsDrawQuickPanel(const MenusFlow *flow, const QuickPanel *panel);
void dash3dsDrawPause(const MenusViewLines lines, DashMenuLayout *layout, const char *backLabel);
void dash3dsDrawStereo(const MenusViewLines lines, const AudioStereoUi *ui, const AudioStereoStatus *status);
/* HOTFIX-3.1 top-screen title card for the frontend (menus): owns a GFX_TOP target while open, so open it only while
 * no other target drives the top screen (menus3dsRun, between race sessions). Port UI, procedural, no retail art.
 * frame = vblank counter (slow road/skyline drift); status and detail are optional one-line summaries. */
/* Original frontend art: loads <root>bg/<pic>.{b,t}.msbg (tools/frontend_bg_pack.py) behind the bottom page and the top
 * card; NULL clears. Missing files fall back to the procedural port UI. Same name twice is a no-op. */
void dash3dsSetBackground(const char *root, const char *pic);
/* Same as dash3dsSetBackground, for loading time: pays the SD read (two 256 KB files, about 175 ms on the console) before the
 * race starts instead of at the first pause. Returns true when both screens' art is resident. */
bool dash3dsPrefetchBackground(const char *root, const char *pic);
/* A page change's backdrop, read within budgetMs a call. True when the pair for pic is in place; false while it is still
 * being read: the caller draws nothing that frame (the screens keep the last one) and asks again next frame. */
bool dash3dsBackgroundReady(const char *root, const char *pic, unsigned budgetMs);
/* Milliseconds of backdrop card read and texture flush since the last call (PAGEHITCH's split of draw=). */
void dash3dsBackgroundTimes(float *readMs, float *flushMs);
/* At loading time: reads the page's two files into the heap (once a run), so that setting it later reads nothing. */
void dash3dsHoldBackground(const char *root, const char *pic);
/* Name of the current page for the top-screen plate (NULL or "" = use the first view line). */
void dash3dsSetPageTitle(const char *title);
bool dash3dsTitleOpen(void);
/* The frontend's render targets (top only while the title card is open), for menus_fe.c. NULL if not open. */
C3D_RenderTarget *dash3dsMenuTarget(bool top);
void dash3dsTitleClose(void);
void dash3dsDrawTitle(unsigned frame, const char *status, const MenusEventPreview *preview);
#endif
#endif
