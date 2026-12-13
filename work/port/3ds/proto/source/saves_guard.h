#ifndef MSR_SAVES_GUARD_H
#define MSR_SAVES_GUARD_H
/* Item 6.2: storage error policy on top of saves_store (3DS-side, not retail).
 *
 * Hazard closed here: if the boot load failed with NO_MEDIA or IO, the game
 * runs on a fresh profile. A later save would then move the player's real
 * (never loaded) save to .bak, and the save after that would replace .bak,
 * losing the real progress. savesSaveGuarded re-probes the card first and
 * refuses to write while an unloaded save exists. */
#include "saves_store.h"

typedef enum {
    SAVES_GUARD_CLEAR = 0,     /* boot load settled: saving is allowed */
    SAVES_GUARD_UNKNOWN        /* boot load could not see the card's contents */
} SavesGuardState;

SavesGuardState savesGuardFromLoad(SavesResult load);

/* Returns SAVES_IO with *blocked=true when the card
 * now shows a save this session never loaded; NO_MEDIA/FULL/IO pass through.
 * The guard clears after successfully creating a save on empty storage. */
SavesResult savesSaveGuarded(const SavesFs *fs, const SavesPaths *paths, SavesGuardState *g,
                             const SavesProfile *p, const SavesSettings *s, bool *blocked);

/* Player-facing text (<= 39 chars, fits the bottom-screen console line). */
const char *savesLoadMessage(SavesResult r);
const char *savesSaveMessage(SavesResult r, bool blocked);

#endif
