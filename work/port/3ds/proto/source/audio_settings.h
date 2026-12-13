#ifndef MSR_AUDIO_SETTINGS_H
#define MSR_AUDIO_SETTINGS_H
/* The audio words of the save's settings block, handed to their consumers (qa/evidence/T2-audio-settings.md). The block is
 * read through settings_msr.h.
 *
 * MASTER CD, MASTER SFX and PLAYER ENGINE are NOT taken from the block: the port's own three sliders drive them (they are
 * mirrored into volCd, volSfx and volEngine), so each setting is applied once.
 * Here: categories PLAYER CAR, OTHER CARS, AMBIENT, EVENT and MENU (S-1), sound mode (S-9) and FRONTEND MUSIC (S-14).
 * Demo music volume is read only under the original's demo flag (S-15) and the port has no demo mode; VMU sounds gate the
 * memory unit's beeper (S-16). Neither has a consumer. */
#include "menus_flow.h"
#include "saves_profile.h"

/* Before the frontend or race audio starts, and harmless while it runs. where: "frontend" or "race", for the log line
 * "AUDIO settings ...", which shows the bytes in effect. port: the player's own three sliders. For "race", call after
 * audioPlayerInit and audioPlayerSetRaceLevels: the line then takes the three levels from the player. */
void audioSettingsApply(const char *where, const SavesProfile *profile, MenusSettings port);
/* A profile just created takes its sound mode from the console's sound setting (S-12, S-13). */
void audioSettingsNewProfile(SavesProfile *profile);
/* A profile without a settings block plays in the console's sound mode. Call before the port first writes the block
 * (msrSettingsFromPort), which would otherwise freeze stereo into it. A profile with a block is left alone. */
void audioSettingsSeedAbsent(SavesProfile *profile);
#endif
