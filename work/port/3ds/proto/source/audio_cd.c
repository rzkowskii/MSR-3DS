/* D9 retail CD mode and Car Stereo state machine (MSR.BIN 0x8c08a578, 0x8c0cbd4e, 0x8c08a8dc, 0x8c082b40). */
#include "audio_cd.h"

#include <stdio.h>
#include <string.h>

/* Retail built-in CD playlists from MSR.BIN 0x8c10a052 (CDs 0..4, 7 tracks) and 0x8c10a078 (CDs 5..7, 9 tracks). */
static const uint8_t kCdBuiltIn[8][9] = {
    {25,  1,  0,  2, 23, 26, 24,  0,  0},   /* CD 0 (7 tracks) */
    { 9, 10, 21, 11,  7, 12,  6,  0,  0},   /* CD 1 (7 tracks) */
    { 5, 22,  4, 18,  3, 19,  8,  0,  0},   /* CD 2 (7 tracks) */
    {25, 10, 24,  9,  0, 21, 11,  0,  0},   /* CD 3 (7 tracks) */
    { 6, 20, 17, 26, 18, 16,  7,  0,  0},   /* CD 4 (7 tracks) */
    { 0,  1,  2,  3,  4,  5,  6,  7,  8},   /* CD 5 (9 tracks: London) */
    { 9, 10, 11, 12, 13, 14, 15, 16, 17},   /* CD 6 (9 tracks: San Francisco) */
    {18, 19, 20, 21, 22, 23, 24, 25, 26},   /* CD 7 (9 tracks: Tokyo) */
};
static const uint8_t kCdBuiltInLen[8] = {7, 7, 7, 7, 7, 9, 9, 9};

/* Retail track durations in seconds (MSR.BIN 0x8c118ff8 -> 0x8c118828). */
static const uint16_t kTrackSecs[AUDIO_CD_TRACK_COUNT] = {
    219, 200, 189, 259, 262, 235, 258, 193, 187,   /* london_00..08 */
    194, 190, 199, 207, 202, 196, 222, 185, 239,   /* sanfran_00..08 */
    259, 232, 208, 207, 220, 198, 211, 200, 184,   /* tokyo_00..08 */
};

static void clearAction(AudioCdAction *act)
{
    if (!act) return;
    act->openTrack = false;
    act->stopVoice = false;
    act->pauseVoice = -1;
    act->trackId = 0;
}

static unsigned nextRand15(uint32_t *state)
{
    *state = (*state) * 0x41c64e6du + 0x3039u;
    return (*state >> 16) & 0x7fffu;
}

void audioCdSettingsDefault(AudioCdSettings *cfg)
{
    if (!cfg) return;
    memset(cfg, 0, sizeof *cfg);
    cfg->radioOn = true;
    cfg->cdIndex = 0;
    cfg->playMode = AUDIO_CD_MODE_NORMAL;
    cfg->personalCount = 0;
}

int audioCdTrackPath(uint8_t trackId, char *out, size_t cap)
{
    static const char *const parts[3] = {"london", "sanfran", "tokyo"};
    if (!out || cap == 0u || trackId >= AUDIO_CD_TRACK_COUNT) return -1;
    const unsigned part = trackId / 9u;
    const unsigned slot = trackId % 9u;
    const int n = snprintf(out, cap, "audio/music/%s_%02u.msa", parts[part], slot);
    return (n > 0 && (size_t)n < cap) ? 0 : -1;
}

uint16_t audioCdTrackDurationSec(uint8_t trackId)
{
    return trackId < AUDIO_CD_TRACK_COUNT ? kTrackSecs[trackId] : 0u;
}

uint8_t audioCdPlaylist(const AudioCdSettings *cfg, uint8_t cdIndex, uint8_t out[AUDIO_CD_MAX_PLAYLIST])
{
    if (!out) return 0u;
    if (cdIndex < 8u) {
        const uint8_t n = kCdBuiltInLen[cdIndex];
        memcpy(out, kCdBuiltIn[cdIndex], n);
        return n;
    }
    if (cdIndex == 8u && cfg) {
        const uint8_t n = cfg->personalCount <= AUDIO_CD_PERSONAL_MAX ? cfg->personalCount : AUDIO_CD_PERSONAL_MAX;
        for (uint8_t i = 0; i < n; i++) {
            out[i] = cfg->personalTracks[i] < AUDIO_CD_TRACK_COUNT ? cfg->personalTracks[i] : 0u;
        }
        return n;
    }
    return 0u;
}

/* Retail 0x8c08a8dc: draw without replacement into p->playlist[0..n-1]. */
static void shufflePlaylist(AudioCdPlayer *p)
{
    const uint8_t n = p->count;
    if (n <= 1u) return;
    uint8_t pool[AUDIO_CD_MAX_PLAYLIST];
    memcpy(pool, p->playlist, n);
    uint8_t rem = n;
    for (uint8_t i = 0; i < n; i++) {
        const unsigned pick = nextRand15(&p->rng) % (unsigned)rem;
        p->playlist[i] = pool[pick];
        for (uint8_t k = (uint8_t)(pick + 1u); k < rem; k++) pool[k - 1u] = pool[k];
        rem--;
    }
}

static void loadActiveCd(AudioCdPlayer *p)
{
    p->count = audioCdPlaylist(&p->cfg, p->cfg.cdIndex, p->playlist);
    if (p->cfg.playMode == AUDIO_CD_MODE_SHUFFLE) shufflePlaylist(p);
    p->index = 0;
    p->gapTicks = 0;
}

void audioCdInit(AudioCdPlayer *p, const AudioCdSettings *cfg, uint32_t seed)
{
    if (!p) return;
    memset(p, 0, sizeof *p);
    if (cfg) p->cfg = *cfg;
    else audioCdSettingsDefault(&p->cfg);
    if (p->cfg.cdIndex >= AUDIO_CD_COUNT) p->cfg.cdIndex = 0;
    if (p->cfg.playMode > AUDIO_CD_MODE_SHUFFLE) p->cfg.playMode = AUDIO_CD_MODE_NORMAL;
    if (p->cfg.personalCount > AUDIO_CD_PERSONAL_MAX) p->cfg.personalCount = AUDIO_CD_PERSONAL_MAX;
    p->rng = seed;
    p->state = AUDIO_CD_STOPPED;
    loadActiveCd(p);
}

void audioCdPlay(AudioCdPlayer *p, AudioCdAction *act)
{
    clearAction(act);
    if (!p || p->count == 0u) {
        if (p) {
            p->state = AUDIO_CD_STOPPED;
            p->trackOpen = false;
        }
        if (act) act->stopVoice = true;
        return;
    }
    if (p->state == AUDIO_CD_PAUSED) {
        p->state = AUDIO_CD_PLAYING;
        if (act) act->pauseVoice = 0;
        return;
    }
    if (p->state == AUDIO_CD_STOPPED) {
        p->state = AUDIO_CD_PLAYING;
        p->gapTicks = 0;
        p->trackOpen = true;
        if (act) {
            act->openTrack = true;
            act->trackId = p->playlist[p->index];
        }
    }
}

void audioCdStop(AudioCdPlayer *p, AudioCdAction *act)
{
    clearAction(act);
    if (!p) return;
    if (p->state != AUDIO_CD_STOPPED || p->trackOpen) {
        p->state = AUDIO_CD_STOPPED;
        p->index = 0;
        p->gapTicks = 0;
        p->trackOpen = false;
        if (act) act->stopVoice = true;
    }
}

void audioCdPauseToggle(AudioCdPlayer *p, AudioCdAction *act)
{
    clearAction(act);
    if (!p) return;
    if (p->state == AUDIO_CD_PLAYING) {
        p->state = AUDIO_CD_PAUSED;
        if (act) act->pauseVoice = 1;
    } else if (p->state == AUDIO_CD_PAUSED) {
        p->state = AUDIO_CD_PLAYING;
        if (act) act->pauseVoice = 0;
    }
}

/* Retail 0x8c089f1c: advances only while index < count - 1 (no wrap). */
bool audioCdNextTrack(AudioCdPlayer *p, AudioCdAction *act)
{
    clearAction(act);
    if (!p || p->count == 0u || (unsigned)p->index + 1u >= (unsigned)p->count) return false;
    p->index++;
    p->gapTicks = 0;
    if (p->state == AUDIO_CD_PLAYING) {
        p->trackOpen = true;
        if (act) {
            act->openTrack = true;
            act->trackId = p->playlist[p->index];
        }
    }
    return true;
}

/* Retail 0x8c089f56: decrements if index > 0, or stays at 0 and restarts track 0. */
bool audioCdPrevTrack(AudioCdPlayer *p, AudioCdAction *act)
{
    clearAction(act);
    if (!p || p->count == 0u) return false;
    if (p->index > 0u) p->index--;
    p->gapTicks = 0;
    if (p->state == AUDIO_CD_PLAYING) {
        p->trackOpen = true;
        if (act) {
            act->openTrack = true;
            act->trackId = p->playlist[p->index];
        }
    }
    return true;
}

/* Retail 0x8c082b40 CHANGE CD: non-wrapping 0..8, reloads playlist at track 0 and starts playing (or stops if empty). */
bool audioCdChangeCd(AudioCdPlayer *p, int delta, AudioCdAction *act)
{
    clearAction(act);
    if (!p || delta == 0) return false;
    const int next = (int)p->cfg.cdIndex + (delta > 0 ? 1 : -1);
    if (next < 0 || next >= (int)AUDIO_CD_COUNT) return false;
    p->cfg.cdIndex = (uint8_t)next;
    loadActiveCd(p);
    if (p->count == 0u) {
        p->state = AUDIO_CD_STOPPED;
        p->trackOpen = false;
        if (act) act->stopVoice = true;
    } else {
        p->state = AUDIO_CD_PLAYING;
        p->trackOpen = true;
        if (act) {
            act->openTrack = true;
            act->trackId = p->playlist[0];
        }
    }
    return true;
}

void audioCdSetPlayMode(AudioCdPlayer *p, uint8_t mode, AudioCdAction *act)
{
    clearAction(act);
    if (!p || mode > AUDIO_CD_MODE_SHUFFLE || p->cfg.playMode == mode) return;
    p->cfg.playMode = mode;
    if (mode != AUDIO_CD_MODE_REPEAT_TRACK) {
        loadActiveCd(p);
        if (p->state == AUDIO_CD_PLAYING && p->count > 0u) {
            p->trackOpen = true;
            if (act) {
                act->openTrack = true;
                act->trackId = p->playlist[0];
            }
        }
    }
}

/* Retail 0x8c0cbd4e + 0x8c08a578: 30-frame gap on natural track end, then advance unless Repeat Track. */
void audioCdTick(AudioCdPlayer *p, bool voiceBusy, AudioCdAction *act)
{
    clearAction(act);
    if (!p || p->state != AUDIO_CD_PLAYING || p->count == 0u) return;
    if (voiceBusy) {
        p->gapTicks = 0;
        return;
    }
    if (!p->trackOpen) return;
    if (p->gapTicks == 0u) {
        p->gapTicks = AUDIO_CD_GAP_TICKS;
        return;
    }
    p->gapTicks--;
    if (p->gapTicks > 0u) return;

    if (p->cfg.playMode != AUDIO_CD_MODE_REPEAT_TRACK) {
        if ((unsigned)p->index + 1u < (unsigned)p->count) p->index++;
        else p->index = 0;
    }
    if (act) {
        act->openTrack = true;
        act->trackId = p->playlist[p->index];
    }
}

int audioCdCurrentTrack(const AudioCdPlayer *p)
{
    if (!p || p->count == 0u || p->index >= p->count) return -1;
    return (int)p->playlist[p->index];
}
