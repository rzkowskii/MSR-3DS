#include "race_radio.h"
#include "audio_player.h"
#include "diag.h"
#include <3ds.h>
#include <stdio.h>
#include <string.h>

static int readRadioIndex(const char *root, const char *relative)
{
    char path[192];
    int length = snprintf(path, sizeof path, "%s%s", root, relative);
    if (length < 0 || (size_t)length >= sizeof path) return -1;
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    int index = fgetc(f);
    int end = fgetc(f);
    if (end == '\r') end = fgetc(f);
    bool valid = index >= '0' && index <= '2' && end == '\n' && fgetc(f) == EOF && !ferror(f);
    fclose(f);
    return valid ? index - '0' : -1;
}

int raceRadioDistrictStation(const char *circuit)
{
    /* 0x8c020630 district order; station = index % 3, and every district after SHIBUYA gives 2 (E3-12). */
    static const char *const district[] = {"FISHERMANS", "FINANCIAL", "PACIFIC", "STJAMES", "TRAFALGAR", "WESTMINSTER",
                                           "ASAKUSA", "SHIBUYA"};
    if (!circuit || !circuit[0]) return -1;
    const size_t n = strcspn(circuit, " _");
    for (unsigned i = 0; i < sizeof district / sizeof district[0]; i++)
        if (strlen(district[i]) == n && !memcmp(circuit, district[i], n)) return (int)(i % 3);
    return 2;
}

void raceRadioSetConditions(RaceRadio *radio, const char *circuit, bool night, unsigned rain)
{
    snprintf(radio->circuit, sizeof radio->circuit, "%s", circuit ? circuit : "");
    radio->night = night;
    radio->rain = rain;
}

/* One volume write, as retail 0x8c089fd2: the radio master (both channels, ducking ignored until its next fade step) or the
 * single stream. */
static void writeIndex(RaceRadio *radio, unsigned index)
{
    index = musicStreamByte(index);      /* sound mode mono: 0.3 of it */
    radio->index = index;
    if (radio->started) radio_set_master(&radio->audio.rad, &radio->audio.env, index);
    else audioPlayerMusicSetGain(musicIndexGain(index));
}

static void applyCdAction(RaceRadio *radio, const AudioCdAction *act)
{
    if (!radio || !radio->started || !act) return;
    if (act->stopVoice) {
        radio_cd_stop(&radio->audio.rad, &radio->audio.env);
    } else if (act->openTrack) {
        radio_cd_play(&radio->audio.rad, &radio->audio.env, act->trackId);
        radio_set_master(&radio->audio.rad, &radio->audio.env, radio->index);
    }
    if (act->pauseVoice >= 0) {
        radio_pause(&radio->audio.rad, &radio->audio.env, act->pauseVoice);
    }
}

/* Race entry (E3-12, E3-7, D9): city, station (or CD track 0 play), clip flags, then the music fades in from silence. */
static void enterRace(RaceRadio *radio)
{
    radio->entering = false;
    if (radio->started) {
        radio_set_flags(&radio->audio.rad, radio->night, radio->rain > 1);
        if (radio->cdMode) {
            AudioCdAction act;
            audioCdPlay(&radio->cd, &act);
            applyCdAction(radio, &act);
        } else {
            radio_audio_select(&radio->audio, radio->city, radio->station);
        }
    }
    musicRampStart(&radio->fadeIn, radio->level, 1);
}

void raceRadioConfigureStereo(RaceRadio *radio, const AudioCdSettings *cfg)
{
    if (!radio) return;
    if (cfg) radio->cdInitCfg = *cfg;
    else audioCdSettingsDefault(&radio->cdInitCfg);
    radio->cdConfigured = true;
}

bool raceRadioPlayerAvailable(const char *root, const char *archiveRoot)
{
    return readRadioIndex(archiveRoot, "station.txt") >= 0 && readRadioIndex(root, "audio/radio_city.txt") >= 0;
}

static bool startRadio(RaceRadio *radio, const char *circuitRoot, const char *archiveRoot, uint32_t seed, bool player)
{
    radio->menuPlayer = player;
    radio->started = radio->held = radio->ticked = false;
    radio->cdMode = radio->stereoPreview = false;
    radio->live = true;
    radio->ticks = radio->holds = 0;
    radio->owed = 0;
    radio->receptionMaster = -1;
    radio->level = audioPlayerMusicSetting();
    if (!radio->cdConfigured) audioCdSettingsDefault(&radio->cdInitCfg);
    audioCdInit(&radio->cd, &radio->cdInitCfg, seed);

    const int configured = readRadioIndex(archiveRoot, "station.txt");
    const int city = configured < 0 ? -1 : readRadioIndex(circuitRoot, "audio/radio_city.txt");
    if (configured >= 0 && city >= 0 && radio_load_tables(archiveRoot)) {
        const int forced = readRadioIndex(archiveRoot, "station_override.txt");
        const int district = raceRadioDistrictStation(radio->circuit);
        radio->city = city;
        if (forced >= 0) {
            radio->station = forced;
            radio->stationSource = "station_override.txt";
        } else if (configured > 0 || district < 0) {
            radio->station = configured;
            radio->stationSource = "station.txt";
        } else {
            radio->station = district;
            radio->stationSource = "district";
        }
        RadioVoiceOps ops = *radio_voice_3ds_ops();
        ops.user = (void *)archiveRoot;
        radio_audio_init(&radio->audio, &ops, seed, radio_clock_3ds, NULL);
        radio->cdMode = !radio->cd.cfg.radioOn;
        if (!radio->cdMode) radio_audio_set_enabled(&radio->audio, 1);
        radio->started = true;
    }
    if (player && !radio->started) {
        radio->live = false;
        return false;
    }
    writeIndex(radio, 0);
    enterRace(radio);
    if (player) {
        diagLog("AUDIO stereo preview city=%d station=%d level=%u", radio->city, radio->station, radio->level);
        return true;
    }
    audioPlayerRaceFadeStart();          /* categories 0..3 fade in from here (T2-audio-settings S-5) */
    diagLog("AUDIO race music=%s level=%u index=%u circuit=\"%s\" city=%d station=%d source=%s night=%d rain=%u",
            radio->started ? (radio->cdMode ? "cd" : "radio") : "stream", radio->level, musicStreamByte(musicLevelIndex(radio->level)), radio->circuit,
            radio->started ? radio->city : -1, radio->started ? radio->station : -1,
            radio->started ? radio->stationSource : "none", radio->night ? 1 : 0, radio->rain);
    return radio->started;
}

/* frames: 30 Hz game frames the fade took, the last one writing nothing. ms: measured, for the blocking fade-out only. */
bool raceRadioStart(RaceRadio *radio, const char *circuitRoot, const char *archiveRoot, uint32_t seed)
{
    return startRadio(radio, circuitRoot, archiveRoot, seed, false);
}

bool raceRadioStartPlayer(RaceRadio *radio, const char *root, const char *archiveRoot, uint32_t seed)
{
    return startRadio(radio, root, archiveRoot, seed, true);
}

static void logRamp(const MusicRamp *ramp, const char *what, unsigned level, unsigned frames, uint32_t ms)
{
    char values[128];
    musicRampText(ramp, values, sizeof values);
    diagLog("AUDIO fade %s level=%u writes=%u frames=%u ms=%u v=%s", what, level, ramp->writes, frames, (unsigned)ms, values);
}

/* One 30 Hz game frame: the runner, then the fade's volume write. */
static void raceTick(RaceRadio *radio)
{
    radio->ticks++;
    if (radio->started) {
        if (radio->cdMode) {
            AudioCdAction act;
            const bool busy = radio->audio.ops.busy(radio->audio.ops.user, RADIO_CH_A) != 0;
            audioCdTick(&radio->cd, busy, &act);
            applyCdAction(radio, &act);
        } else {
            radio_audio_frame(&radio->audio);
        }
    }
    if (!radio->menuPlayer && !radio->held) audioPlayerRaceFadeTick();
    if (radio->held || !radio->fadeIn.active) return;
    unsigned index;
    if (musicRampFrame(&radio->fadeIn, MUSIC_RACE_STEPS, &index)) writeIndex(radio, index);
    else logRamp(&radio->fadeIn, "race-in", radio->level, radio->fadeIn.writes + 1u, (radio->fadeIn.writes + 1u) * 1000u / MUSIC_RACE_HZ);
}

bool raceRadioMenuMutes(bool menuFrame, const MenusFlow *flow)
{
    if (!menuFrame) return false;
    if (flow->state == MENUS_PAUSE || (flow->state == MENUS_CONFIRM && flow->confirm == MENUS_CONFIRM_QUIT_RACE)) return true;
    return flow->result.abandoned;
}

void raceRadioUpdate(RaceRadio *radio, bool paused)
{
    audioPlayerUpdate();
    if (!radio->live) return;
    if (paused != radio->held) {
        radio->held = paused;
        radio->receptionMaster = -1;
        if (!paused) radio->stereoPreview = false;
        if (paused) radio->holds++;
        if (paused) radio->fadeIn.active = 0;
        /* E3-14: the pause menu only sets volume 0; resume writes the player's level. A restart enters instead. */
        if (!radio->entering) writeIndex(radio, paused ? 0 : musicLevelIndex(radio->level));
        diagLog("AUDIO race music pause=%d index=%u ticks=%u", paused ? 1 : 0, radio->index, (unsigned)radio->ticks);
    }
    if (radio->entering && !paused) enterRace(radio);

    const uint64_t now = svcGetSystemTick();
    if (!radio->ticked) {
        radio->ticked = true;
        radio->owed = SYSCLOCK_ARM11;                      /* first frame: one tick at once */
    } else {
        const uint64_t elapsed = now - radio->lastTick;
        if (elapsed <= SYSCLOCK_ARM11 / 4u) radio->owed += elapsed * MUSIC_RACE_HZ;   /* longer: a suspend, not caught up */
    }
    radio->lastTick = now;
    while (radio->owed >= SYSCLOCK_ARM11) {
        radio->owed -= SYSCLOCK_ARM11;
        raceTick(radio);
    }
}

void raceRadioSetReception(RaceRadio *radio, int masterIndex)
{
    if (!radio || !radio->live || !radio->started || radio->cdMode || masterIndex < 0) return;
    if (radio->held || radio->entering || radio->fadeIn.active) return;
    const unsigned idx = (unsigned)masterIndex > 255u ? 255u : (unsigned)masterIndex;
    radio->receptionMaster = (int)idx;
    writeIndex(radio, idx);
}

void raceRadioGetStereo(const RaceRadio *radio, AudioCdSettings *out)
{
    if (!out) return;
    audioCdSettingsDefault(out);
    if (!radio) return;
    *out = radio->cd.cfg;
    out->radioOn = !radio->cdMode;
}

void raceRadioGetStereoStatus(const RaceRadio *radio, AudioStereoStatus *out)
{
    if (!out) return;
    memset(out, 0, sizeof *out);
    if (!radio) return;
    out->cdMode = radio->cdMode;
    out->station = radio->station;
    out->cdIndex = radio->cd.cfg.cdIndex;
    out->trackIndex = radio->cd.index;
    out->trackCount = radio->cd.count;
    out->trackId = audioCdCurrentTrack(&radio->cd);
    out->playState = radio->cd.state;
    if (radio->cdMode && radio->started && out->trackId >= 0 && out->playState != AUDIO_CD_STOPPED) {
        const RadioVoiceOps *ops = &radio->audio.ops;
        const uint32_t rate = ops->rate(ops->user, RADIO_CH_A);
        if (rate) {
            const uint32_t elapsed = ops->frames(ops->user, RADIO_CH_A) / rate;
            const uint16_t duration = audioCdTrackDurationSec((uint8_t)out->trackId);
            out->elapsedSec = elapsed < duration ? (uint16_t)elapsed : duration;
        }
    }
}

void raceRadioSetStereoPreview(RaceRadio *radio, bool active)
{
    if (!radio || !radio->live || radio->stereoPreview == active) return;
    radio->stereoPreview = active;
    if (radio->held && !radio->entering) {
        writeIndex(radio, active ? musicLevelIndex(radio->level) : 0u);
        diagLog("AUDIO stereo preview=%d mode=%s index=%u", active ? 1 : 0,
                radio->cdMode ? "cd" : "radio", radio->index);
    }
}

void raceRadioSeekNext(RaceRadio *radio)
{
    if (!radio || !radio->live || !radio->started || radio->cdMode) return;
    radio_next_station(&radio->audio.rad);
    radio->station = (int)radio->audio.rad.stn;
    diagLog("AUDIO stereo seek next station=%d", radio->station);
}

void raceRadioSeekPrev(RaceRadio *radio)
{
    if (!radio || !radio->live || !radio->started || radio->cdMode) return;
    radio_prev_station(&radio->audio.rad);
    radio->station = (int)radio->audio.rad.stn;
    diagLog("AUDIO stereo seek prev station=%d", radio->station);
}

void raceRadioSetCdMode(RaceRadio *radio, bool cdMode)
{
    if (!radio || !radio->live || !radio->started || radio->cdMode == cdMode) return;
    if (cdMode) {
        /* Retail 0x8c08a48c: disable radio and leave CD stopped until Play or Change CD. */
        radio_audio_set_enabled(&radio->audio, 0);
        radio->cdMode = true;
        radio->cd.cfg.radioOn = false;
        radio->cd.state = AUDIO_CD_STOPPED;
        radio->cd.trackOpen = false;
        diagLog("AUDIO stereo mode=cd cd=%u tracks=%u", (unsigned)radio->cd.cfg.cdIndex, (unsigned)radio->cd.count);
    } else {
        /* Retail 0x8c08a49c: stop CD voice, re-enable radio and resume station playback. */
        AudioCdAction act;
        audioCdStop(&radio->cd, &act);
        applyCdAction(radio, &act);
        radio->cdMode = false;
        radio->cd.cfg.radioOn = true;
        radio_audio_set_enabled(&radio->audio, 1);
        radio_audio_select(&radio->audio, radio->city, radio->station);
        writeIndex(radio, radio->held && !radio->stereoPreview ? 0u : musicLevelIndex(radio->level));
        diagLog("AUDIO stereo mode=radio station=%d", radio->station);
    }
}

void raceRadioCdPlay(RaceRadio *radio)
{
    if (!radio || !radio->live || !radio->started || !radio->cdMode) return;
    AudioCdAction act;
    audioCdPlay(&radio->cd, &act);
    applyCdAction(radio, &act);
}

void raceRadioCdStop(RaceRadio *radio)
{
    if (!radio || !radio->live || !radio->started || !radio->cdMode) return;
    AudioCdAction act;
    audioCdStop(&radio->cd, &act);
    applyCdAction(radio, &act);
}

void raceRadioCdPause(RaceRadio *radio)
{
    if (!radio || !radio->live || !radio->started || !radio->cdMode) return;
    AudioCdAction act;
    audioCdPauseToggle(&radio->cd, &act);
    applyCdAction(radio, &act);
}

void raceRadioCdNextTrack(RaceRadio *radio)
{
    if (!radio || !radio->live || !radio->started || !radio->cdMode) return;
    AudioCdAction act;
    if (audioCdNextTrack(&radio->cd, &act)) applyCdAction(radio, &act);
}

void raceRadioCdPrevTrack(RaceRadio *radio)
{
    if (!radio || !radio->live || !radio->started || !radio->cdMode) return;
    AudioCdAction act;
    if (audioCdPrevTrack(&radio->cd, &act)) applyCdAction(radio, &act);
}

void raceRadioCdChangeCd(RaceRadio *radio, int delta)
{
    if (!radio || !radio->live || !radio->started || !radio->cdMode) return;
    AudioCdAction act;
    if (audioCdChangeCd(&radio->cd, delta, &act)) applyCdAction(radio, &act);
}

/* The same transport drives both native control panels. City selection is
 * only for the Options player. On the road the district chooses the city. */
void raceRadioStereoAction(RaceRadio *radio, AudioStereoAction action)
{
    if (!radio || !radio->live || !radio->started) return;
    switch (action) {
    case AUDIO_STEREO_ACT_SEEK_NEXT: raceRadioSeekNext(radio); break;
    case AUDIO_STEREO_ACT_SEEK_PREV: raceRadioSeekPrev(radio); break;
    case AUDIO_STEREO_ACT_TO_CD: raceRadioSetCdMode(radio, true); break;
    case AUDIO_STEREO_ACT_CD_PLAY: raceRadioCdPlay(radio); break;
    case AUDIO_STEREO_ACT_CD_STOP: raceRadioCdStop(radio); break;
    case AUDIO_STEREO_ACT_CD_PAUSE: raceRadioCdPause(radio); break;
    case AUDIO_STEREO_ACT_TRACK_PREV: raceRadioCdPrevTrack(radio); break;
    case AUDIO_STEREO_ACT_TRACK_NEXT: raceRadioCdNextTrack(radio); break;
    case AUDIO_STEREO_ACT_CD_PREV: raceRadioCdChangeCd(radio, -1); break;
    case AUDIO_STEREO_ACT_CD_NEXT: raceRadioCdChangeCd(radio, 1); break;
    case AUDIO_STEREO_ACT_TO_RADIO: raceRadioSetCdMode(radio, false); break;
    case AUDIO_STEREO_ACT_CITY_NEXT:
    case AUDIO_STEREO_ACT_CITY_PREV:
        if (!radio->menuPlayer || radio->cdMode) break;
        radio->city = (radio->city + (action == AUDIO_STEREO_ACT_CITY_NEXT ? 1 : 2)) % 3;
        radio_audio_set_enabled(&radio->audio, 0);
        radio_audio_select(&radio->audio, radio->city, radio->station);
        radio_audio_set_enabled(&radio->audio, 1);
        radio_set_master(&radio->audio.rad, &radio->audio.env, radio->index);
        break;
    default: break;
    }
}

void raceRadioRestart(RaceRadio *radio)
{
    if (!radio->live) return;
    radio->receptionMaster = -1;
    radio->stereoPreview = false;
    if (radio->started && radio->cdMode) {
        AudioCdAction act;
        audioCdStop(&radio->cd, &act);
        applyCdAction(radio, &act);
    }
    radio->fadeIn.active = 0;
    writeIndex(radio, 0);
    radio->entering = true;
}

/* E3-7: 9 writes at 30 Hz while the picture fades out, then the stream stops. The race session is over here, so this holds
 * the last picture for the 1/3 s (the original keeps fading its picture instead). */
static void fadeOut(RaceRadio *radio)
{
    MusicRamp ramp;
    musicRampStart(&ramp, radio->level, 0);
    const uint64_t start = svcGetSystemTick();
    unsigned frame = 0;
    while (ramp.active) {
        const unsigned due = (unsigned)((svcGetSystemTick() - start) * MUSIC_RACE_HZ / SYSCLOCK_ARM11);
        while (frame < due && ramp.active) {
            unsigned index;
            if (radio->started && !radio->cdMode) radio_audio_frame(&radio->audio);
            if (musicRampFrame(&ramp, MUSIC_RACE_STEPS, &index)) writeIndex(radio, index);
            frame++;
        }
        audioPlayerUpdate();
        if (ramp.active) svcSleepThread(2000000);
    }
    logRamp(&ramp, "race-out", radio->level, frame, (uint32_t)((svcGetSystemTick() - start) * 1000u / SYSCLOCK_ARM11));
}

void raceRadioStop(RaceRadio *radio)
{
    if (!radio->live) return;
    if (radio->menuPlayer) {
        diagLog("AUDIO stereo preview closed ticks=%u", (unsigned)radio->ticks);
    } else if (!radio->ticked || aptShouldClose()) {
        diagLog("AUDIO fade race-out skipped (%s)", radio->ticked ? "app closing" : "race never ran");
    } else if (radio->held || radio->entering) {
        diagLog("AUDIO fade race-out skipped (left from the pause menu) index=%u", radio->index);
    } else fadeOut(radio);
    if (!radio->menuPlayer) diagLog("AUDIO race music end ticks=%u pauses=%u", (unsigned)radio->ticks, (unsigned)radio->holds);
    if (radio->started) {
        if (radio->cdMode) radio_cd_stop(&radio->audio.rad, &radio->audio.env);
        else radio_audio_set_enabled(&radio->audio, 0);
    }
    radio->started = radio->live = radio->stereoPreview = false;
}
