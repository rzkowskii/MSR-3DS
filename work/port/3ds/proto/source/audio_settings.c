/* Audio consumers of the save's settings block (see audio_settings.h). Compiled only for the 3DS build. */
#include "audio_settings.h"

#ifdef __3DS__
#include "audio_cd_save.h"
#include "audio_codec.h"
#include "audio_player.h"
#include "diag.h"
#include "frontend_audio.h"
#include "music_fade.h"
#include "settings_msr.h"

#include <3ds.h>
#include <string.h>

/* The byte ndspInit itself reads for its output mode: 0 mono, 1 stereo, 2 surround (S-13). The original has no surround,
 * so anything but mono is stereo; a failed read is stereo, as the original's failed flash read is (S-12). */
#define CONSOLE_SOUND_BLOCK 0x00070001u

static bool consoleStereo(void)
{
	u8 mode = 1;
	if (R_FAILED(cfguInit())) return true;
	const Result rc = CFGU_GetConfigInfoBlk2(1, CONSOLE_SOUND_BLOCK, &mode);
	cfguExit();
	return R_FAILED(rc) || mode != 0;
}

/* The original's slider byte, trunc(percent * 255 / 100) (S-1). */
static unsigned percentByte(int32_t percent) { return (unsigned)percent * 255u / 100u; }

void audioSettingsApply(const char *where, const SavesProfile *profile, MenusSettings port)
{
	MsrSettings s;
	msrSettingsRead(profile, &s);
	const bool present = msrSettingsPresent(profile);
	if (!present) s.soundStereo = consoleStereo();
	const unsigned car = percentByte(s.volPlayerCar), others = percentByte(s.volOtherCars), ambient = percentByte(s.volAmbient),
	               event = percentByte(s.volEvent), menu = percentByte(s.volMenu);
	audioPlayerSetCategoryByte(AUDIO_CAT_PLAYER_CAR, car);
	audioPlayerSetCategoryByte(AUDIO_CAT_OTHER_CARS, others);
	audioPlayerSetCategoryByte(AUDIO_CAT_AMBIENT, ambient);
	audioPlayerSetCategoryByte(AUDIO_CAT_EVENT, event);
	audioPlayerSetCategoryByte(AUDIO_CAT_MENU, menu);
	audioPlayerSetStereo(s.soundStereo);
	musicSetMono(!s.soundStereo);
	feAudioSetMusic(s.frontendMusic != 0);
	/* In a race the player's own levels are logged: a run without the player's sliders keeps the player's defaults. In the
	 * frontend the sliders are what the next frame hands to the player. */
	unsigned music = port.musicVolume, sfx = audioSliderByte(port.sfxVolume), engine = audioSliderByte(port.engineVolume);
	if (strcmp(where, "race") == 0) audioPlayerLevels(&music, &sfx, &engine);
	diagLog("AUDIO settings where=%s block=%s stereo=%d frontend_music=%d cd_byte=%u sfx_byte=%u engine_byte=%u car_byte=%u"
	        " others_byte=%u ambient_byte=%u event_byte=%u menu_byte=%u demo_percent=%ld",
	        where, present ? "save" : "absent", (int)s.soundStereo, (int)s.frontendMusic,
	        musicStreamByte(musicLevelIndex(music)), sfx, engine, car, others, ambient, event, menu, (long)s.volDemoMusic);
}

void audioSettingsNewProfile(SavesProfile *profile)
{
	const bool stereo = consoleStereo();
	if (!msrSettingsPresent(profile)) msrSettingsInit(profile);
	MsrSettings s;
	msrSettingsRead(profile, &s);
	s.soundStereo = stereo;
	msrSettingsWrite(profile, &s);
	AudioCdSettings cd;
	audioCdSettingsDefault(&cd);
	audioCdWriteSave(profile, &cd);
	diagLog("AUDIO settings new profile stereo=%d (console sound setting)", stereo ? 1 : 0);
}

void audioSettingsSeedAbsent(SavesProfile *profile)
{
	/* F13: the old build wrote the camera word alone into a profile without a block, which then read as a block of zeros
	 * (sound mono, music off, every volume 0). Such a block holds nothing but lastCamera, which settings_msr.h does not
	 * count: put the new-profile block back and keep the camera. Told apart from a player who set every option to zero
	 * only by that all-zero rest, which the original's new-profile values (vibration, miles, ghost car, tyre smoke, VMU
	 * sounds on, centre 13) make an unlikely page; such a player gets the defaults back, once. */
	const int32_t camera = savesGetI32(profile, 0x3e8);
	if (!msrSettingsPresent(profile) && camera > 0 && camera <= 4) {
		audioSettingsNewProfile(profile);
		savesSetI32(profile, 0x3e8, camera);
		diagLog("SETTINGS repaired a block that held only lastCamera=%d (F13): new-profile values restored", (int)camera);
		return;
	}
	if (!msrSettingsPresent(profile)) {
		if (!consoleStereo()) audioSettingsNewProfile(profile);   /* a stereo console is what the block-less default already is */
		return;
	}
	/* A block the old build wrote after a Settings save that followed the camera word: the three mirrored volumes set and
	 * every audio word 0 (sound mode, menu music, five categories, demo music). It counts as present, so only this brings
	 * the sound back. A real choice of all eight at 0 is not told apart from it and gets the defaults once (as D25). */
	static const unsigned audioWords[] = {0x178, 0x17c, 0x188, 0x1a0, 0x1a8, 0x1b0, 0x1b8, 0x1c0};
	bool allZero = true;
	for (unsigned i = 0; i < sizeof audioWords / sizeof audioWords[0]; i++) allZero = allZero && savesGetU32(profile, audioWords[i]) == 0;
	const int32_t mode = savesGetI32(profile, 0x178);
	if (allZero || (mode != 0 && mode != 1)) {
		MsrSettings s;
		msrSettingsRead(profile, &s);   /* a word out of range reads as new-profile */
		s.soundStereo = consoleStereo();
		if (allZero) {
			s.frontendMusic = 1; s.volDemoMusic = 100; s.volPlayerCar = 100; s.volOtherCars = 100;
			s.volAmbient = 100; s.volEvent = 100; s.volMenu = 100;
		}
		msrSettingsWrite(profile, &s);
		/* The radio words (+0x120..) are not part of MsrSettings. The original's new-profile init sets radioOn to 1 (0x8c069576),
		 * and the old build never wrote them, so a block repaired as above holds four zero words that read as CD mode. Such a
		 * block never went through the stereo page: put the new-profile radio mode back. A block with sound words intact is not
		 * touched: a zero radio word set can be a real CD 0 / normal / no personal list choice there. */
		if (allZero && savesGetU32(profile, AUDIO_SAVE_OFF_RADIO_ON) == 0 && savesGetU32(profile, AUDIO_SAVE_OFF_CD_INDEX) == 0 &&
		    savesGetU32(profile, AUDIO_SAVE_OFF_PERSONAL_COUNT) == 0 && savesGetU32(profile, AUDIO_SAVE_OFF_CD_PLAY_MODE) == 0)
			savesSetI32(profile, AUDIO_SAVE_OFF_RADIO_ON, 1);
		diagLog(allZero ? "SETTINGS repaired a block whose audio words were all 0 (F13, old build): new-profile values restored"
		                : "SETTINGS repaired a sound mode outside 0/1: the console's mode restored");
	}
}
#endif
