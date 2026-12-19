#ifndef MSR_AUDIO_STEREO_UI_H
#define MSR_AUDIO_STEREO_UI_H
/* D9 in-race Car Stereo (I.C.E.) page controller & view (qa/evidence/E3c-menu-vol-reception-cd.md section 4.4).
 * Reached from MENUS_PAUSE via X; unmutes music while SFX stays paused (0x8c081f08) and re-mutes on exit (0x8c082b40).
 * Pure C99 state/view; no 3DS dependency. */
#include <stdbool.h>
#include <stdint.h>
#include "audio_cd.h"
#include "menus_flow.h"
#include "menus_view.h"
#include "dash_layout.h"

typedef struct {
    bool open;
    int cursor;
    bool options;
} AudioStereoUi;

typedef enum {
    AUDIO_STEREO_ACT_NONE = 0,
    AUDIO_STEREO_ACT_CLOSE,          /* B or Back: close page and re-mute music */
    AUDIO_STEREO_ACT_UNPAUSE,        /* START: close page and resume race */
    AUDIO_STEREO_ACT_SEEK_NEXT,      /* Radio row 0 */
    AUDIO_STEREO_ACT_SEEK_PREV,      /* Radio row 1 */
    AUDIO_STEREO_ACT_TO_CD,          /* Radio row 2 -> CD mode */
    AUDIO_STEREO_ACT_CD_PLAY,        /* CD row 0 */
    AUDIO_STEREO_ACT_CD_STOP,        /* CD row 1 */
    AUDIO_STEREO_ACT_CD_PAUSE,       /* CD row 2 */
    AUDIO_STEREO_ACT_TRACK_PREV,     /* CD row 3 Left */
    AUDIO_STEREO_ACT_TRACK_NEXT,     /* CD row 3 Right */
    AUDIO_STEREO_ACT_CD_PREV,        /* CD row 4 Left */
    AUDIO_STEREO_ACT_CD_NEXT,        /* CD row 4 Right */
    AUDIO_STEREO_ACT_TO_RADIO,       /* CD row 5 -> Radio mode */
    AUDIO_STEREO_ACT_CITY_NEXT, AUDIO_STEREO_ACT_CITY_PREV
} AudioStereoAction;

/* Snapshot of current stereo playback state for rendering the page (populated from RaceRadio). */
typedef struct {
    bool cdMode;
    int station;                     /* 0..2 when in Radio mode */
    uint8_t cdIndex;                 /* 0..8 */
    uint8_t trackIndex;              /* 0..trackCount-1 */
    uint8_t trackCount;              /* 0..16 */
    int trackId;                     /* 0..26, or -1 if empty */
    AudioCdPlayState playState;
    uint16_t elapsedSec;             /* decoded playback clock, held while paused */
} AudioStereoStatus;

void audioStereoOpen(AudioStereoUi *ui);
void audioStereoClose(AudioStereoUi *ui);
/* Process one frame of menu buttons (MENUS_BTN_* mask). Returns action for caller to apply to RaceRadio. */
AudioStereoAction audioStereoStep(AudioStereoUi *ui, bool cdMode, uint32_t pressed);
/* The touch surface uses the same rows and actions as the pad. */
typedef struct {
    DashRect rect;
    int row;
    uint32_t button;
    const char *label;
} AudioStereoKey;
const AudioStereoKey *audioStereoKeys(bool cdMode, unsigned *count);
AudioStereoAction audioStereoTouch(AudioStereoUi *ui, bool cdMode, int x, int y);
/* Host-readable rows and the native control panel's two header lines. */
void audioStereoRender(const AudioStereoUi *ui, const AudioStereoStatus *st, MenusViewLines out);

#endif
