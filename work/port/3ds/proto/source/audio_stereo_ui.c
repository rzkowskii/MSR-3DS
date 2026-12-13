/* D9 in-race Car Stereo (I.C.E.) page controller & view (MSR.BIN 0x8c081504 / 0x8c082b40). */
#include "audio_stereo_ui.h"

#include <stdio.h>
#include <string.h>

enum { RADIO_ROWS = 4, CD_ROWS = 7 };

void audioStereoOpen(AudioStereoUi *ui)
{
    if (!ui) return;
    ui->open = true;
    ui->cursor = 0;
}

void audioStereoClose(AudioStereoUi *ui)
{
    if (!ui) return;
    ui->open = false;
    ui->cursor = 0;
}

AudioStereoAction audioStereoStep(AudioStereoUi *ui, bool cdMode, uint32_t pressed)
{
    if (!ui || !ui->open) return AUDIO_STEREO_ACT_NONE;
    const int rows = cdMode ? CD_ROWS : RADIO_ROWS;
    if (ui->cursor < 0 || ui->cursor >= rows) ui->cursor = 0;

    if (pressed & MENUS_BTN_START) {
        audioStereoClose(ui);
        return AUDIO_STEREO_ACT_UNPAUSE;
    }
    if (pressed & MENUS_BTN_B) {
        audioStereoClose(ui);
        return AUDIO_STEREO_ACT_CLOSE;
    }
    if (pressed & MENUS_BTN_UP) {
        ui->cursor = ui->cursor > 0 ? ui->cursor - 1 : rows - 1;
        return AUDIO_STEREO_ACT_NONE;
    }
    if (pressed & MENUS_BTN_DOWN) {
        ui->cursor = (ui->cursor + 1) % rows;
        return AUDIO_STEREO_ACT_NONE;
    }

    if (!cdMode) {
        if (!(pressed & MENUS_BTN_A)) return AUDIO_STEREO_ACT_NONE;
        switch (ui->cursor) {
        case 0: return AUDIO_STEREO_ACT_SEEK_NEXT;
        case 1: return AUDIO_STEREO_ACT_SEEK_PREV;
        case 2: ui->cursor = 0; return AUDIO_STEREO_ACT_TO_CD;
        default: audioStereoClose(ui); return AUDIO_STEREO_ACT_CLOSE;
        }
    }

    /* CD mode (retail 0x8c082b40): 0 Play, 1 Stop, 2 Pause, 3 Change Track (L/R), 4 Change CD (L/R), 5 Radio Mode, 6 Back. */
    if (ui->cursor == 3) {
        if (pressed & (MENUS_BTN_LEFT | MENUS_BTN_L)) return AUDIO_STEREO_ACT_TRACK_PREV;
        if (pressed & (MENUS_BTN_RIGHT | MENUS_BTN_R | MENUS_BTN_A)) return AUDIO_STEREO_ACT_TRACK_NEXT;
        return AUDIO_STEREO_ACT_NONE;
    }
    if (ui->cursor == 4) {
        if (pressed & (MENUS_BTN_LEFT | MENUS_BTN_L)) return AUDIO_STEREO_ACT_CD_PREV;
        if (pressed & (MENUS_BTN_RIGHT | MENUS_BTN_R | MENUS_BTN_A)) return AUDIO_STEREO_ACT_CD_NEXT;
        return AUDIO_STEREO_ACT_NONE;
    }
    if (!(pressed & MENUS_BTN_A)) return AUDIO_STEREO_ACT_NONE;
    switch (ui->cursor) {
    case 0: return AUDIO_STEREO_ACT_CD_PLAY;
    case 1: return AUDIO_STEREO_ACT_CD_STOP;
    case 2: return AUDIO_STEREO_ACT_CD_PAUSE;
    case 5: ui->cursor = 0; return AUDIO_STEREO_ACT_TO_RADIO;
    default: audioStereoClose(ui); return AUDIO_STEREO_ACT_CLOSE;
    }
}

void audioStereoRender(const AudioStereoUi *ui, const AudioStereoStatus *st, MenusViewLines out)
{
    memset(out, 0, sizeof(MenusViewLines));
    if (!ui || !st) return;
    int row = 0;
    snprintf(out[row++], MENUS_VIEW_COLS, "Car Stereo");
    if (!st->cdMode) {
        snprintf(out[row++], MENUS_VIEW_COLS, "Radio  Station %d", st->station >= 0 ? st->station + 1 : 1);
        out[row++][0] = '\0';
        static const char *const labels[RADIO_ROWS] = {"Seek next", "Seek previous", "CD player mode", "Back"};
        for (int i = 0; i < RADIO_ROWS && row < MENUS_VIEW_ROWS; i++)
            snprintf(out[row++], MENUS_VIEW_COLS, "%c %s", ui->cursor == i ? '>' : ' ', labels[i]);
        return;
    }

    static const char *const stateName[3] = {"Stopped", "Playing", "Paused"};
    const uint16_t secs = st->trackId >= 0 ? audioCdTrackDurationSec((uint8_t)st->trackId) : 0u;
    if (st->trackCount > 0u && st->trackId >= 0) {
        snprintf(out[row++], MENUS_VIEW_COLS, "CD %u  TRK %u/%u  %u:%02u  %s",
                 (unsigned)st->cdIndex + 1u, (unsigned)st->trackIndex + 1u, (unsigned)st->trackCount,
                 (unsigned)(secs / 60u), (unsigned)(secs % 60u),
                 stateName[st->playState <= AUDIO_CD_PAUSED ? st->playState : 0]);
    } else {
        snprintf(out[row++], MENUS_VIEW_COLS, "CD %u  Empty  Stopped", (unsigned)st->cdIndex + 1u);
    }
    out[row++][0] = '\0';
    static const char *const labels[CD_ROWS] = {
        "Play", "Stop", "Pause", "Change track  <L/R>", "Change CD  <L/R>", "Radio mode", "Back"
    };
    for (int i = 0; i < CD_ROWS && row < MENUS_VIEW_ROWS; i++)
        snprintf(out[row++], MENUS_VIEW_COLS, "%c %s", ui->cursor == i ? '>' : ' ', labels[i]);
}
