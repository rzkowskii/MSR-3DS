#include "saves_guard.h"

SavesGuardState savesGuardFromLoad(SavesResult load)
{
    return (load == SAVES_NO_MEDIA || load == SAVES_IO || load == SAVES_FULL || load == SAVES_CATALOG_MISMATCH)
        ? SAVES_GUARD_UNKNOWN : SAVES_GUARD_CLEAR;
}

SavesResult savesSaveGuarded(const SavesFs *fs, const SavesPaths *paths, SavesGuardState *g,
                             const SavesProfile *p, const SavesSettings *s, bool *blocked)
{
    if (blocked) *blocked = false;
    if (!g) return SAVES_IO;
    if (*g == SAVES_GUARD_UNKNOWN) {
        SavesResult r = savesSaveIfEmpty(fs, paths, p, s, blocked);
        if (r == SAVES_OK) *g = SAVES_GUARD_CLEAR;
        return r;
    }
    return savesSave(fs, paths, p, s);
}

const char *savesLoadMessage(SavesResult r)
{
    switch (r) {
    case SAVES_OK: case SAVES_NOT_FOUND: return NULL;
    case SAVES_RECOVERED_TMP: return "Loaded save from interrupted write";
    case SAVES_RECOVERED_BAK: return "Loaded previous save from backup";
    case SAVES_CORRUPT: return "Save damaged: new profile (files kept)";
    case SAVES_NO_MEDIA: return "No SD card: progress will not be saved";
    case SAVES_FULL: return "SD card full: progress may not save";
    case SAVES_CATALOG_MISMATCH: return "Save is from another pack. It is left as it is: progress will not save";
    default: return "SD card error: save not read";
    }
}

const char *savesSaveMessage(SavesResult r, bool blocked)
{
    if (r == SAVES_CATALOG_MISMATCH) return "Save belongs to a different event catalog";
    if (r == SAVES_TIME_ATTACK_MISMATCH) return "Save conflicts with other Time Attack records";
    if (r == SAVES_CAR_CATALOG_MISMATCH) return "Save conflicts with other car unlocks";
    if (r == SAVES_ROUTE_CATALOG_MISMATCH) return "Save conflicts with other circuit slots";
    if (blocked) return "Save not loaded: restart to keep it";
    switch (r) {
    case SAVES_OK: return NULL;
    case SAVES_NO_MEDIA: return "No SD card: progress not saved";
    case SAVES_FULL: return "SD card full: progress not saved";
    default: return "SD card error: progress not saved";
    }
}
