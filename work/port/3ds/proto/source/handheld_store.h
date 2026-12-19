/* Optional 3DS settings. Neither slot is part of the player's VMS or the game pack. */
#ifndef MSR_HANDHELD_STORE_H
#define MSR_HANDHELD_STORE_H
#include "handheld.h"
#include "saves_store.h"

/* root is the application's SD directory, including its trailing slash. A missing or
 * unrecognised pair leaves the launch defaults and wide.txt in effect. */
bool handheldLoad(const SavesFs *fs, const char *root, HandheldPrefs *prefs);
bool handheldSave(const SavesFs *fs, const char *root, const HandheldPrefs *prefs);
#endif
