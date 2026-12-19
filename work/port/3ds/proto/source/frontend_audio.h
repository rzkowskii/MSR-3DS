#ifndef MSR_FRONTEND_AUDIO_H
#define MSR_FRONTEND_AUDIO_H
/* Frontend-owned audio lifecycle (3DS build only).
 *
 * One audio player owner at a time: the frontend opens the audio player before the menus run and hands it over
 * (feAudioHandoff: workers joined, wave buffers cleared, banks freed, NDSP left running) before a race session starts;
 * the race session opens its own on the same NDSP and releases it the same way; the frontend reopens when the menus come
 * back. feAudioClose at the end of main shuts NDSP down.
 *
 * Cues: CURSORBANK (audio/sfx/CURSORBANK.mss) program 0 for Chapter-list navigation and program 1 for a confirmed
 * Chapter selection, only for cues the flow raised from processed widget actions (menusFlowTakeCue). Evidence:
 * lanes/audio-assets-20261203/README.md "Menu samples and action bindings" (MSR.BIN 0x8c0afcac wrappers 0x8c0b0a14 and
 * 0x8c0b0a3e, volume argument 200). No other page is bound: back, cancel, unavailable items and cursor programs 2-4
 * have no route evidence yet.
 *
 * Music: the retail frontend plays a three-track list, TOKYO.AFS ids 9, 10, 11 (frontend_music/tokyo_09.msa, _10, _11 in
 * the pack), in order and wrapping, from the start of every frontend entry until the race hand-over (frontend_music.h;
 * evidence lanes/audio-assets-20261203/FRONTEND-MUSIC.md). The FRONTEND MUSIC setting (default on) is feAudioSetMusic, fed
 * from the save block by audio_settings.c; the 3DS Settings page has no entry for it yet. A pack without the clips plays no
 * music.
 * Level: the player's music volume as the retail MASTER CD index (music_fade.h). 0.5 s of silence between tracks. */
#include "menus_flow.h"
#include <stdbool.h>

/* root: pack root with trailing slash. testRun: automated/benchmark run (master locked at 0). soundOn: the player's
 * sound setting. musicVolume: the saved 0..10 level, applied before the first track starts. Idempotent while open. Returns the CURSORBANK slot, or -1 when the bank is missing (the cues are then
 * skipped; the menus still run). */
int feAudioOpen(const char *root, bool testRun, bool soundOn, unsigned musicVolume);
/* Apply the player's sound setting to the open player (Settings page, applied on save). */
void feAudioSetSound(bool soundOn);
/* FRONTEND MUSIC on/off (retail default on): off is stream volume 0, the list keeps advancing, no hand-over ramp. */
void feAudioSetMusic(bool musicOn);
/* Temporarily replace the menu playlist with a specific pack-relative clip: the Credits' track 23 "Club Paris" (retail
 * 0x8c06ab5e: one-track list, repeats, stream byte 0xff whatever MASTER CD says; the Credits never touch it). If the pack lacks the
 * clip nothing changes and the menu list plays on (log "override absent"). feAudioStopTrack restores the menu list the way
 * retail 0x8c06ab96(1) does: list index 1, at the MASTER CD level (or 0 with FRONTEND MUSIC off). */
void feAudioPlayTrack(const char *rel);
void feAudioStopTrack(void);
/* Give the Options player both music voices until it returns them. */
bool feAudioLeaveList(void);
void feAudioReturnToList(void);
/* Boot, before the first feAudioOpen and outside any frame loop: audioPlayerPrewarm (audio.cfg read once, ndspInit once when the
 * config asks for the DSP) plus one "PERF AUDIO prewarm ms=N cfg=0|1 dsp=up|none|failed" line. Idempotent; the entry still works
 * without it. */
void feAudioPrewarm(const char *root);
/* Once per menu frame: plays the flow's pending cue (if any) and advances the player. */
void feAudioFrame(MenusFlow *flow);
/* Hand over to the race session: fades the menu music out (1/3 s, music_fade.h), lets the confirm cue finish (up to 250 ms, never in a test run), joins the workers, clears
 * the voices and frees the banks but leaves ndspInit running, so the race session's audioPlayerInit and the frontend's
 * next feAudioOpen reuse it (one ndspInit for the whole app). Idempotent. Returns false if a worker did not stop. */
bool feAudioHandoff(void);
/* Final close (end of main, or exit from the frontend): like the hand-over but also calls ndspExit, including for an NDSP
 * a finished race session left running. Safe when the frontend is not open. Returns false if a worker did not stop. */
bool feAudioClose(void);
bool feAudioIsOpen(void);
#endif
