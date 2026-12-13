#ifndef MSR_AUDIO_CD_H
#define MSR_AUDIO_CD_H
/* D9 retail CD mode and Car Stereo state machine (qa/evidence/E3c-menu-vol-reception-cd.md section 4).
 * Covers the 9 retail CD playlists (MSR.BIN 0x8c10a052, 0x8c10a078, 0x8c10a25e), 27 race tracks (0x8c118828/0x8c118ff8),
 * play modes Normal/Repeat-Track/Shuffle (0x8c08a578, 0x8c08a8dc), 30-frame inter-track gap (0x8c0cbd4e), non-wrapping
 * Next/Prev track and CD navigation (0x8c089f1c, 0x8c089f56, 0x8c082b40), and Dreamcast save block persistence
 * (0x8c06949a, 0x8c069694 at save offsets +0x120..+0x170).
 * Pure C99, no 3DS dependency, no retail strings. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AUDIO_CD_COUNT 9u
#define AUDIO_CD_TRACK_COUNT 27u
#define AUDIO_CD_PERSONAL_MAX 16u
#define AUDIO_CD_MAX_PLAYLIST 16u
#define AUDIO_CD_GAP_TICKS 30u        /* 0x8c0cbd4e: 30 frames = 1.0 s at 30 Hz in race */

/* Retail Dreamcast save offsets (RAM - 0x8c186044, settings block at +0x120). */
#define AUDIO_SAVE_OFF_RADIO_ON       0x120u
#define AUDIO_SAVE_OFF_CD_INDEX       0x124u
#define AUDIO_SAVE_OFF_PERSONAL_COUNT 0x128u
#define AUDIO_SAVE_OFF_PERSONAL_LIST  0x130u
#define AUDIO_SAVE_OFF_CD_PLAY_MODE   0x170u

typedef enum {
    AUDIO_CD_STOPPED = 0,
    AUDIO_CD_PLAYING = 1,
    AUDIO_CD_PAUSED = 2
} AudioCdPlayState;

typedef enum {
    AUDIO_CD_MODE_NORMAL = 0,         /* retail internal 4: repeat playlist */
    AUDIO_CD_MODE_REPEAT_TRACK = 1,   /* retail internal 1: repeat current track */
    AUDIO_CD_MODE_SHUFFLE = 2         /* retail internal 3: draw without replacement */
} AudioCdPlayMode;

typedef struct {
    bool radioOn;                                    /* true = Radio mode (default), false = CD mode */
    uint8_t cdIndex;                                 /* 0..8 */
    uint8_t playMode;                                /* AudioCdPlayMode 0..2 */
    uint8_t personalCount;                           /* 0..16 */
    uint8_t personalTracks[AUDIO_CD_PERSONAL_MAX];   /* track IDs 0..26 */
} AudioCdSettings;

typedef struct {
    AudioCdSettings cfg;
    uint8_t playlist[AUDIO_CD_MAX_PLAYLIST];         /* active ordered track IDs 0..26 */
    uint8_t count;                                   /* 0..16 */
    uint8_t index;                                   /* 0..count-1 */
    AudioCdPlayState state;
    uint32_t gapTicks;                               /* countdown on natural track end */
    uint32_t rng;                                    /* LCG state for shuffle (0x8c02fc08) */
    bool trackOpen;                                  /* a track was opened on the voice */
} AudioCdPlayer;

typedef struct {
    bool openTrack;      /* open `trackId` on voice 0 */
    bool stopVoice;      /* close voice 0 */
    int pauseVoice;      /* -1 unchanged, 0 unpause, 1 pause */
    uint8_t trackId;     /* valid when openTrack is true (0..26) */
} AudioCdAction;

/* New-profile defaults (0x8c069576): radioOn=true, cdIndex=0, playMode=0, personalCount=0. */
void audioCdSettingsDefault(AudioCdSettings *cfg);

/* Track metadata: pack-relative path ("audio/music/<part>_<NN>.msa") and retail duration in seconds (0x8c118828). */
int audioCdTrackPath(uint8_t trackId, char *out, size_t cap);
uint16_t audioCdTrackDurationSec(uint8_t trackId);
/* Copy built-in playlist for CD 0..7 (or Personal CD 8 from cfg) into out[16]; returns count (0..16). */
uint8_t audioCdPlaylist(const AudioCdSettings *cfg, uint8_t cdIndex, uint8_t out[AUDIO_CD_MAX_PLAYLIST]);

/* Initialize player from settings and RNG seed; loads active CD playlist at index 0 in STOPPED state. */
void audioCdInit(AudioCdPlayer *p, const AudioCdSettings *cfg, uint32_t seed);
/* Retail playback controls (0x8c089eb4, 0x8c089ed4, 0x8c089ef4, 0x8c089f1c, 0x8c089f56, 0x8c082b40). */
void audioCdPlay(AudioCdPlayer *p, AudioCdAction *act);
void audioCdStop(AudioCdPlayer *p, AudioCdAction *act);
void audioCdPauseToggle(AudioCdPlayer *p, AudioCdAction *act);
bool audioCdNextTrack(AudioCdPlayer *p, AudioCdAction *act);
bool audioCdPrevTrack(AudioCdPlayer *p, AudioCdAction *act);
bool audioCdChangeCd(AudioCdPlayer *p, int delta, AudioCdAction *act);
void audioCdSetPlayMode(AudioCdPlayer *p, uint8_t mode, AudioCdAction *act);
/* One 30 Hz race tick while in CD mode. voiceBusy = audioPlayerMusicVoiceBusy(0). */
void audioCdTick(AudioCdPlayer *p, bool voiceBusy, AudioCdAction *act);

/* Currently selected track ID (0..26), or -1 if playlist is empty. */
int audioCdCurrentTrack(const AudioCdPlayer *p);

#endif
