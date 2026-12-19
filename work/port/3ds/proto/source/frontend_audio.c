/* Frontend audio lifecycle (see frontend_audio.h). Compiled only for the 3DS build. */
#ifdef __3DS__
#include "frontend_audio.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "audio_player.h"
#include "diag.h"
#include "frontend_music.h"
#include "music_fade.h"

#include <3ds.h>

#define CURSOR_BANK_REL "audio/sfx/CURSORBANK.mss"
#define CUE_VOLUME (200.0f / 255.0f)   /* retail wrappers send volume byte 200 */
#define FE_CUE_DRAIN_MS 250u           /* longest a hand-over waits for the confirm cue */

static char g_root[192];        /* pack root of the open player, to look for a page track before it replaces the menu list */
static bool g_open, g_testRun;
static bool g_soundOn = true;
static bool g_musicOn = true;   /* retail FRONTEND MUSIC default is on (MSR.BIN 0x8c069576 stores 1 at settings+0x5c) */
static bool g_override;         /* true while a page-specific track (e.g. Credits) overrides g_music */
static int g_cursorBank = -1;
static bool g_cursorPending;   /* the cursor bank is still loading on its helper thread (audioPlayerLoadBankAsync) */
static u64 g_openTick;
static unsigned g_cues;
static FrontendMusic g_music;
static unsigned g_level = MUSIC_LEVEL_DEFAULT;   /* the player's music volume 0..10, from the flow's settings */
static u64 g_lastTick;

static int musicOpenClip(const char *rel) { return audioPlayerMusicOpenAsync(rel, 0); }   /* the list advances; no loop; opened on the reader thread */
static void musicPause(int paused) { audioPlayerMusicVoicePause(0, paused); }
static const FrontendMusicOps g_musicOps = { musicOpenClip, audioPlayerMusicPlaying, musicPause, audioPlayerMusicStop };

static void tapLine(const char *text) { diagLog("%s", text); }

static unsigned musicLevelOf(unsigned volume) { return volume <= 10 ? volume : MUSIC_LEVEL_DEFAULT; }

/* Retail Credits (0x8c06ab5e): one-track list [23], mode 4, then 0x8c089fd2(0xff). The credits routine never calls the
 * MASTER CD routine 0x8c0696c6, so the stream sits at 255 whatever MASTER CD and FRONTEND MUSIC say. */
#define CREDITS_STREAM_INDEX 255u
/* Leaving the Credits: 0x8c06ab96(1) restarts the three-track list at index 1 (DreamOn, 0x8c1ac2d4, is 0 in retail). */
#define CREDITS_RETURN_LIST_INDEX 1

/* The menu stream's volume byte. FRONTEND MUSIC off writes 0 and leaves the stream running (T2-audio-settings S-14). */
static unsigned menuIndex(void) { return g_musicOn ? musicStreamByte(musicLevelIndex(g_level)) : 0u; }
/* The byte the stream sits at now: a page track (Credits) at full, the menu list at the player's level. */
static unsigned streamIndex(void) { return g_override ? musicStreamByte(CREDITS_STREAM_INDEX) : menuIndex(); }

/* The cursor bank finished loading (or failed) since the last look: say so once. wait: block for it (a cue is due). */
static void settleCursorBank(bool wait)
{
	if (!g_cursorPending) return;
	const int st = wait ? audioPlayerBankWait(g_cursorBank) : audioPlayerBankState(g_cursorBank);
	if (st == 0) return;
	g_cursorPending = false;
	const unsigned ms = (unsigned)((svcGetSystemTick() - g_openTick) * 1000ull / SYSCLOCK_ARM11);
	if (st > 0) { diagLog("PERF AUDIO frontend cursor bank ready after=%ums%s", ms, wait ? " waited=1" : ""); return; }
	diagLog("PERF AUDIO frontend cursor bank failed rc=%d after=%ums", st, ms);
	g_cursorBank = -1;   /* no cue, as when the synchronous load failed */
}

void feAudioPrewarm(const char *root)
{
	const u64 t0 = svcGetSystemTick();
	const int did = audioPlayerPrewarm(root);
	diagLog("PERF AUDIO prewarm ms=%u cfg=%d dsp=%s", (unsigned)((svcGetSystemTick() - t0) * 1000ull / SYSCLOCK_ARM11),
	        (did & AUDIO_PREWARM_CFG) != 0, (did & AUDIO_PREWARM_DSP_FAILED) ? "failed" : (did & AUDIO_PREWARM_DSP) ? "up" : "none");
}

int feAudioOpen(const char *root, bool testRun, bool soundOn, unsigned musicVolume)
{
	if (g_open) return g_cursorBank;
	g_testRun = testRun;
	snprintf(g_root, sizeof g_root, "%s", root ? root : "");
	const u64 entryStart = svcGetSystemTick();
	audioPlayerInit(root, testRun ? AUDIO_INIT_TEST : (soundOn ? 0u : AUDIO_INIT_MUTED));
	g_open = true;
	g_override = false;
	g_cues = 0;
	g_soundOn = soundOn;
	/* The bank is read on a helper thread: the 200 KiB SD read was 74 ms of the game thread at every entry (A-menu-entry-open).
	 * -6: the helper is busy or could not start, so load it here as before. */
	g_cursorBank = audioPlayerLoadBankAsync(CURSOR_BANK_REL);
	if (g_cursorBank == -6) g_cursorBank = audioPlayerLoadBank(CURSOR_BANK_REL);
	g_cursorPending = g_cursorBank >= 0 && audioPlayerBankState(g_cursorBank) == 0;
	g_openTick = entryStart;
	g_level = musicLevelOf(musicVolume);
	audioPlayerMusicSetGain(musicIndexGain(menuIndex()));   /* the player's level at once: no fade in (E3-9) */
	g_lastTick = svcGetSystemTick();
	fmusicStart(&g_music, &g_musicOps, g_soundOn);   /* list index 0 on every frontend entry, like the retail start routine */
	diagLog("AUDIO frontend open %s cursor_bank=%d music=%s opened=%u gave_up=%d", audioPlayerStatus(), g_cursorBank,
	        g_musicOn && g_soundOn ? "on" : "off", g_music.opened, g_music.gaveUp ? 1 : 0);
	diagLog("PERF AUDIO frontend entry ms=%u bank=%s", (unsigned)((svcGetSystemTick() - entryStart) * 1000ull / SYSCLOCK_ARM11),
	        g_cursorPending ? "loading" : g_cursorBank >= 0 ? "ready" : "none");
	return g_cursorBank;
}

void feAudioSetSound(bool soundOn)
{
	g_soundOn = soundOn;
	if (!g_open) return;
	audioPlayerSetMuted(g_testRun || !soundOn);
	if (g_override) audioPlayerMusicVoicePause(0, !g_soundOn);
	else fmusicSetEnabled(&g_music, g_soundOn);   /* sound off holds the music in place: nothing is read while it is silent */
	diagLog("AUDIO frontend sound=%d %s", soundOn ? 1 : 0, audioPlayerStatus());
}

void feAudioPlayTrack(const char *relWanted)
{
	if (!g_open || !relWanted || !*relWanted) return;
	/* The pack builder puts the retail radio archive under radio/ (candidate-1213: radio/audio/music/tokyo_05.msa), and a pack
	 * that carries the clip on its own has it at audio/music/: the Credits clip is looked for in both places. */
	char path[256], alt[96];
	const char *rel = relWanted;
	FILE *probe = snprintf(path, sizeof path, "%s%s", g_root, rel) < (int)sizeof path ? fopen(path, "rb") : NULL;
	if (!probe && snprintf(alt, sizeof alt, "radio/%s", relWanted) < (int)sizeof alt
	    && snprintf(path, sizeof path, "%s%s", g_root, alt) < (int)sizeof path) {
		probe = fopen(path, "rb");
		if (probe) rel = alt;
	}
	if (!probe) {   /* a pack without the clip: nothing changes, the menu list plays on (the Credits still run) */
		diagLog("AUDIO frontend override absent=%s: the menu list plays on", relWanted);
		return;
	}
	fclose(probe);
	const int listIndex = g_music.index;
	if (g_override) {
		audioPlayerMusicStop();
		g_override = false;
	} else {
		fmusicStop(&g_music);
	}
	if (g_soundOn && audioPlayerMusicOpenAsync(rel, 1) >= 0) {   /* mode 4 over a one-track list: the clip repeats */
		g_override = true;
		audioPlayerMusicSetGain(musicIndexGain(streamIndex()));
		diagLog("AUDIO frontend override open=%s index=%u", rel, streamIndex());
	} else {
		fmusicStartAt(&g_music, &g_musicOps, g_soundOn, listIndex);
		diagLog("AUDIO frontend override skipped=%s sound=%d: the menu list plays on", rel, g_soundOn ? 1 : 0);
	}
}

void feAudioStopTrack(void)
{
	if (!g_override) return;
	g_override = false;
	if (!g_open) return;
	audioPlayerMusicStop();
	audioPlayerMusicSetGain(musicIndexGain(menuIndex()));   /* back to MASTER CD (0x8c0696c6), or 0 with FRONTEND MUSIC off */
	fmusicStartAt(&g_music, &g_musicOps, g_soundOn, CREDITS_RETURN_LIST_INDEX);
	diagLog("AUDIO frontend override stop: menu list from index=%d level index=%u", g_music.index, menuIndex());
}

bool feAudioLeaveList(void)
{
	if (!g_open || g_override) return false;
	fmusicStop(&g_music);  /* retains the current list index */
	return true;
}

void feAudioReturnToList(void)
{
	if (!g_open || g_override || aptShouldClose()) return;
	audioPlayerMusicSetGain(musicIndexGain(menuIndex()));
	fmusicStartAt(&g_music, &g_musicOps, g_soundOn, g_music.index);
	g_lastTick = svcGetSystemTick();
	diagLog("AUDIO frontend playlist restored index=%d gain=%u", g_music.index, menuIndex());
}

void feAudioSetMusic(bool musicOn)
{
	g_musicOn = musicOn;
	if (!g_open) return;
	audioPlayerMusicSetGain(musicIndexGain(streamIndex()));   /* also takes up a changed sound mode */
	diagLog("AUDIO frontend music=%d index=%u track=%d opened=%u", musicOn ? 1 : 0, streamIndex(), g_music.index, g_music.opened);
}

void feAudioFrame(MenusFlow *flow)
{
	const MenusCue cue = menusFlowTakeCue(flow);   /* always drained, so a cue never outlives the frontend */
	if (!g_open) return;
	/* the cursor sound follows the player's SFX setting (the retail slider is inside the volume byte) */
	audioPlayerSetRaceLevels(flow->settings.musicVolume, flow->settings.sfxVolume, flow->settings.engineVolume);
	settleCursorBank(cue != MENUS_CUE_NONE);   /* a cue never waits for later than the rest of the read, and is never dropped */
	if (cue != MENUS_CUE_NONE && g_cursorBank >= 0) {
		const int program = cue == MENUS_CUE_SELECT ? MENUS_CUE_BANK_PROGRAM_SELECT : MENUS_CUE_BANK_PROGRAM_NAVIGATE;
		const int voice = audioPlayerPlayCue(AUDIO_CAT_MENU, g_cursorBank, program, 1.0f, CUE_VOLUME, 0.0f, 0);
		g_cues++;
		diagLog("AUDIO frontend cue=%s program=%d voice=%d state=%d cursor=%d", cue == MENUS_CUE_SELECT ? "select" : "navigate",
		        program, voice, (int)flow->state, flow->cursor);
	}
	const unsigned level = musicLevelOf(flow->settings.musicVolume);
	if (level != g_level) {
		g_level = level;
		audioPlayerMusicSetGain(musicIndexGain(streamIndex()));
		diagLog("AUDIO frontend music level=%u index=%u", level, streamIndex());
	}
	audioPlayerUpdate();
	if (g_override && !audioPlayerMusicPlaying()) {   /* the looped override clip could not be opened (or died): back to the list, as a failed open did */
		g_override = false;
		const bool resume = g_soundOn;
		fmusicStart(&g_music, &g_musicOps, resume);
		diagLog("AUDIO frontend override ended, back to the list");
	}
	const u64 now = svcGetSystemTick();
	const u64 us = (now - g_lastTick) * 1000000ull / SYSCLOCK_ARM11;
	g_lastTick = now;
	const bool wasGap = g_music.gap;
	/* after the player's update: a finished clip is followed by the gap and then the next list entry */
	if (!g_override) fmusicUpdate(&g_music, us > 1000000ull ? 1000000u : (uint32_t)us);
	if (!g_override && g_music.gap != wasGap)
		diagLog("AUDIO frontend music gap=%d track=%d ended=%u", g_music.gap ? 1 : 0, g_music.index, g_music.ended);
}

/* Race hand-over: the retail frontend fades the music out over 20 frames at 60 Hz under "NOW LOADING", holding the screen,
 * before it stops the stream (E3-6). Steady-state menu playback and Race 1 hand-over ramp from MASTER CD (g_level); retail's
 * Race 2+ quirk where 0x8c059594 leaves 0x8c1a3f40=1 and ramps from DEMO MUSIC (E3c section 1) is intentionally not copied.
 * This blocks for that third of a second; the screen is already waiting for the load. Nothing to fade: returns at once. */
static void fadeOutForRace(void)
{
	/* FRONTEND MUSIC off: the original opens its fade gate only when on (S-14). */
	if (!g_musicOn || !g_music.active || g_music.paused || !audioPlayerMusicPlaying()) {
		diagLog("AUDIO fade frontend-handoff skipped (no music playing)");
		return;
	}
	MusicRamp ramp;
	musicRampStart(&ramp, g_level, 0);
	const u64 start = svcGetSystemTick();
	unsigned frame = 0;
	while (ramp.active) {
		const unsigned due = (unsigned)((svcGetSystemTick() - start) * MUSIC_FRONTEND_HZ / SYSCLOCK_ARM11);
		unsigned index = 0;
		bool write = false;
		while (frame < due && ramp.active) {   /* a late call writes only the newest value */
			if (musicRampFrame(&ramp, MUSIC_FRONTEND_STEPS, &index)) write = true;
			frame++;
		}
		if (write) audioPlayerMusicSetGain(musicIndexGain(musicStreamByte(index)));
		audioPlayerUpdate();
		if (ramp.active) svcSleepThread(2000000);
	}
	char values[128];
	musicRampText(&ramp, values, sizeof values);
	diagLog("AUDIO fade frontend-handoff level=%u writes=%u ms=%u v=%s", g_level, ramp.writes,
	        (unsigned)((svcGetSystemTick() - start) * 1000ull / SYSCLOCK_ARM11), values);
}

/* Frontend closes: workers joined and voices cleared. keepNdsp leaves ndspInit running for the race session. */
static bool closeFrontend(bool keepNdsp)
{
	diagLog("AUDIO frontend close cues=%u music_opened=%u music_ended=%u music_wraps=%u", g_cues, g_music.opened, g_music.ended,
	        g_music.wraps);
	if (g_override) {
		audioPlayerMusicStop();
		g_override = false;
	}
	fmusicStop(&g_music);   /* the retail frontend exit routine stops the stream before the race starts */
	audioPlayerLog(tapLine);
	g_open = false;
	g_cursorBank = -1;
	g_cursorPending = false;
	return keepNdsp ? audioPlayerRelease() : audioPlayerExit();
}

bool feAudioHandoff(void)
{
	if (!g_open) return true;
	fadeOutForRace();
	/* The confirm cue is usually still sounding when the race starts; let it finish (capped) before the voices are cleared.
	 * Test runs are silent and skip the wait. */
	const int unfinished = g_testRun ? 0 : audioPlayerDrainSfx(FE_CUE_DRAIN_MS);
	if (unfinished) diagLog("AUDIO frontend cue still playing after %u ms, cut", (unsigned)FE_CUE_DRAIN_MS);
	return closeFrontend(true);
}

bool feAudioClose(void)
{
	/* Also releases an NDSP that a finished race session left running (audioPlayerRelease). */
	if (!g_open) return audioPlayerExit();
	return closeFrontend(false);
}

bool feAudioIsOpen(void) { return g_open; }
#endif
