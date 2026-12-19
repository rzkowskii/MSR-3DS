#ifndef MSR_RACE_RADIO_H
#define MSR_RACE_RADIO_H

#include <stdbool.h>
#include <stdint.h>
#include "audio_cd.h"
#include "audio_stereo_ui.h"
#include "menus_flow.h"
#include "music_fade.h"
#include "radio_audio.h"

/* Race music (qa/evidence/E3-music-fade-radio.md): the radio, or the single looped stream when the pack has no radio.
 * Level changes are the retail ones: fade in over 1/3 s at race entry, silent but running while a pause menu is up, back to
 * the player's level on resume, fade out over 1/3 s when the race is left unpaused, nothing when it is left from the pause
 * menu. The runner and the fades tick at 30 Hz of elapsed time, whatever the frame rate. */
typedef struct {
    RadioAudio audio;
    bool started;                 /* the radio runs */
    bool live;                    /* race music is controlled here (radio or stream) */
    bool held;                    /* a pause menu is up: volume 0 */
    bool entering;                /* a race entry fade-in waits for the next frame without a menu */
    bool ticked;
    char circuit[32];             /* raceRadioSetConditions */
    bool night;
    unsigned rain;
    int city, station;
    const char *stationSource;    /* "district", "station.txt" or "station_override.txt" */
    unsigned level, index;        /* player's music volume 0..10; volume index last written */
    int receptionMaster;          /* E3-16 tunnel radio master override, -1 when none */
    MusicRamp fadeIn;
    uint64_t lastTick, owed;      /* system ticks; owed is in ticks times 30 */
    uint32_t ticks, holds;
    /* D9 retail CD mode & Car Stereo page preview (qa/evidence/E3c-menu-vol-reception-cd.md section 4) */
    bool cdConfigured;
    bool cdMode;
    bool stereoPreview;
    bool menuPlayer;              /* Options owns the music voices, no race effects or exit fade */
    AudioCdSettings cdInitCfg;
    AudioCdPlayer cd;
} RaceRadio;

/* Retail district station (E3-12): district index % 3 from a circuit id such as "PACIFIC 01"; -1 for an empty id. */
int raceRadioDistrictStation(const char *circuit);
/* Before raceRadioStart. The two retail clip flags (qa/evidence/E3b-radio-flags.md): night is the city-clock night test
 * 0x8c0461ec at race setup (not the pack's scene variant); the second is rain level above 1. */
void raceRadioSetConditions(RaceRadio *radio, const char *circuit, bool night, unsigned rain);
/* Circuit and shared archive roots end with '/'. The latter outlives the race. False: no radio in this pack, the caller
 * may open the single music stream; its level is still handled here. Call after audioPlayerSetRaceLevels.
 * <archive>station.txt enables the radio. The station is the circuit's district, except: <archive>station_override.txt
 * (0..2) forces one, and so does a station.txt edited to 1 or 2 (packs are built with 0). */
bool raceRadioStart(RaceRadio *radio, const char *circuitRoot, const char *archiveRoot, uint32_t seed);
bool raceRadioPlayerAvailable(const char *root, const char *archiveRoot);
bool raceRadioStartPlayer(RaceRadio *radio, const char *root, const char *archiveRoot, uint32_t seed);
void raceRadioStereoAction(RaceRadio *radio, AudioStereoAction action);
/* raceRadioUpdate's paused argument for the in-session menu on screen. The pause menu, its quit confirm and everything after
 * an abandoned race mute (E3-14). Retail E3-15 (qa/evidence/E3c-menu-vol-reception-cd.md section 2): opening the in-race pause
 * page after finish (page 5) mutes and skips the exit ramp; Results itself runs in the frontend after exit. In the port,
 * non-abandoned Results and the retry pages behind it stay audible and ramp out when leaving. */
bool raceRadioMenuMutes(bool menuFrame, const MenusFlow *flow);
/* Once per rendered frame; also advances the audio player. paused: raceRadioMenuMutes. */
void raceRadioUpdate(RaceRadio *radio, bool paused);
/* E3-16 tunnel reception ducking/restore (retail 0x8c089fd2); ignored if masterIndex < 0, paused, or fading in. */
void raceRadioSetReception(RaceRadio *radio, int masterIndex);
/* The race restarts: silent until the next unpaused frame, then tune in again and fade in. */
void raceRadioRestart(RaceRadio *radio);
/* Before raceRadioStart: load saved Radio/CD mode, CD index, play mode and personal CD playlist (D9). */
void raceRadioConfigureStereo(RaceRadio *radio, const AudioCdSettings *cfg);
void raceRadioGetStereo(const RaceRadio *radio, AudioCdSettings *out);
void raceRadioGetStereoStatus(const RaceRadio *radio, AudioStereoStatus *out);
/* Car Stereo page open/close while paused (0x8c081f08 / 0x8c082b40): unmutes music while SFX stays held. */
void raceRadioSetStereoPreview(RaceRadio *radio, bool active);
/* Retail Car Stereo actions (0x8c0cc318, 0x8c0cc33a, 0x8c08a48c, 0x8c08a49c, 0x8c082b40). */
void raceRadioSeekNext(RaceRadio *radio);
void raceRadioSeekPrev(RaceRadio *radio);
void raceRadioSetCdMode(RaceRadio *radio, bool cdMode);
void raceRadioCdPlay(RaceRadio *radio);
void raceRadioCdStop(RaceRadio *radio);
void raceRadioCdPause(RaceRadio *radio);
void raceRadioCdNextTrack(RaceRadio *radio);
void raceRadioCdPrevTrack(RaceRadio *radio);
void raceRadioCdChangeCd(RaceRadio *radio, int delta);
/* Race end. Unpaused: fades out first, blocking for 1/3 s. */
void raceRadioStop(RaceRadio *radio);

#endif
