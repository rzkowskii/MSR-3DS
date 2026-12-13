#ifndef MSR_FRONTEND_MUSIC_H
#define MSR_FRONTEND_MUSIC_H
/* Frontend (title and menu) music playlist. Pure logic over a small ops table, so the host tests drive it without a sound
 * device; frontend_audio.c binds it to the audio player.
 *
 * Retail rule (lanes/audio-assets-20261203/FRONTEND-MUSIC.md): the frontend start routine MSR.BIN 0x8c01df50 sets the
 * music player to mode 4 (sequential, wraps), loads the three-track list {27,28,29} = TOKYO.AFS ids 9, 10, 11 (52 s,
 * 150 s, 232 s), selects list index 0 and plays; the music player (0x8c08a578) advances to the next entry when a track ends
 * and wraps after the last. The FRONTEND MUSIC setting (default on) gates the volume; the frontend exit routine
 * (0x8c01e040) stops the stream, and the next frontend entry starts again at index 0. */
#include <stdbool.h>
#include <stdint.h>

#define FMUSIC_TRACKS 3
#define FMUSIC_GAP_US 500000u    /* silence between two list entries: 30 frames at 60 Hz (qa/evidence/E3 E3-10) */
extern const char *const FMUSIC_PATHS[FMUSIC_TRACKS];   /* under the pack root: frontend_music/tokyo_09.msa, _10, _11 */

typedef struct {
	int (*open)(const char *rel);   /* starts the clip (no loop); < 0 on failure */
	int (*playing)(void);           /* non-zero while the current clip still has audio queued */
	void (*pause)(int paused);      /* hold or resume the current clip */
	void (*stop)(void);
} FrontendMusicOps;

typedef struct {
	const FrontendMusicOps *ops;
	int index;                      /* list index of the current (or next) track */
	int failures;                   /* consecutive failed opens */
	bool enabled, active, paused, gaveUp, gap;
	uint32_t gapUs;                 /* silence passed since the last track ended, while gap is set */
	unsigned opened, ended, wraps;
} FrontendMusic;

/* Frontend entry: list index 0. With enabled=false nothing is opened until fmusicSetEnabled(true). */
void fmusicStart(FrontendMusic *m, const FrontendMusicOps *ops, bool enabled);
/* The same from list index `index` (out of range: 0). Retail leaves the Credits with 0x8c06ab96(1): list index 1. */
void fmusicStartAt(FrontendMusic *m, const FrontendMusicOps *ops, bool enabled, int index);
/* The port's sound setting: off pauses the clip in place (nothing is read while paused), on resumes it, or starts it. */
void fmusicSetEnabled(FrontendMusic *m, bool enabled);
/* Once per frame, after the player's own update: when the current track ended, waits FMUSIC_GAP_US of elapsed time and then
 * starts the next one. */
void fmusicUpdate(FrontendMusic *m, uint32_t elapsedUs);
/* Frontend exit. Idempotent. */
void fmusicStop(FrontendMusic *m);
#endif
