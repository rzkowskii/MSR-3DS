#ifndef RADIO_AUDIO_H
#define RADIO_AUDIO_H
/* r2-music: glue between the radio runner (radio_runner.h) and two music voices.  No libctru here: the host supplies a
 * RadioVoiceOps (the NDSP implementation is in audio_player_voices.diff; the host test uses radio_voice_host.c).
 * MUSIC IS OFF BY DEFAULT: radio_audio_init leaves the runner disabled (snd state 6, radio off) until
 * radio_audio_set_enabled(ra, 1) is called, and every channel is still gated by the audio player's master/mute locks. */
#include "radio_runner.h"

typedef struct RadioVoiceOps {
    void *user;
    int (*open)(void *u, int voice, const char *rel);        /* start decoding rel from frame 0; 0 = ok, <0 = missing/bad */
    void (*close)(void *u, int voice);
    int (*busy)(void *u, int voice);                         /* 1 while the clip still has frames to play */
    uint32_t (*frames)(void *u, int voice);                  /* frames played so far (0 before the first buffer is consumed) */
    uint32_t (*rate)(void *u, int voice);                    /* sample rate of the open clip, 0 when none */
    void (*gain)(void *u, int voice, float linear);          /* 0..1, applied below the player's master gate */
    void (*pause)(void *u, int voice, int on);
} RadioVoiceOps;

typedef struct RadioAudio {
    Radio rad;
    RadioEnv env;
    RadioVoiceOps ops;
    uint32_t lcg;
    int snd;                                  /* 3 = radio running, 6 = stopped (the retail _DAT_8c54fe80 values) */
    int (*clock_fn)(void *u, int *minute, int *second);
    void *clock_user;
    int opened[2], failed[2];                 /* counters for the log line */
    int active[2];                            /* 1 between start and stop/finish of a voice */
    uint32_t log_opens, log_open_fail;
    int firstPart, firstClip, lastPart[2], lastClip[2];
    uint32_t fail_frames[2];                  /* a clip that failed to open reads as fully played (duration from the game table) */
    int fail_run, gave_up;                    /* 8 failed opens in a row switch the radio off (pack missing) */
} RadioAudio;

/* ADXT centibel volume (k_radio_voltab, -960..0) to linear gain: 10^(v/200).  -960 (and below) is exactly 0. */
float radio_audio_gain(int32_t cb);
/* Pack path of a clip: "audio/music/<london|sanfran|tokyo|voice>_<NN>.msa" (same names as tools/prepare_audio_pack.py). */
int radio_audio_path(char *out, unsigned n, int part, int id);

void radio_audio_init(RadioAudio *ra, const RadioVoiceOps *ops, uint32_t seed,
                      int (*clock_fn)(void *u, int *minute, int *second), void *clock_user);
void radio_audio_set_enabled(RadioAudio *ra, int on);     /* on: radio on + running; off: stops both voices */
void radio_audio_select(RadioAudio *ra, int city, int stn);   /* city 0 sanfran, 1 london, 2 tokyo (retail record order) */
void radio_audio_frame(RadioAudio *ra);                   /* once per game frame (after the audio player update) */
/* 3DS backend (radio_voice_3ds.c, needs audio_player_voices.diff) */
const RadioVoiceOps *radio_voice_3ds_ops(void);
int radio_clock_3ds(void *u, int *minute, int *second);
#endif
