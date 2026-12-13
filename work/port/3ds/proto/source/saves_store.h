#ifndef MSR_SAVES_STORE_H
#define MSR_SAVES_STORE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "saves_vms.h"

/* Crash-safe SD storage. The store uses exclusive renames (Kingdom3DS
 * hardware lesson, qa/3ds-diagnostics-study.md). Write <name>.tmp,
 * read it back, move a valid
 * <name> to <name>.bak, rename .tmp over the now free name, roll back on
 * failure. If .tmp is the first recoverable copy, promote it before staging
 * a new save. Loads take the first valid of main, .tmp, .bak. A file that fails
 * validation is archived as <name>.rejected (then .rejected2, ...), never used as the
 * backup and never deleted. A save bound to another event catalog is renamed to
 * <name>.old<n> (savesSetAsideForeign); those names are never written again. */

typedef enum {
    SAVES_FS_OK = 0, SAVES_FS_NOENT, SAVES_FS_EXISTS, SAVES_FS_FULL, SAVES_FS_IO, SAVES_FS_NOMEDIA
} SavesFsStatus;

typedef struct {
    void *user;
    /* Read up to cap bytes of a regular file. On success *len gets its full size. */
    SavesFsStatus (*readAll)(void *user, const char *path, uint8_t *buf, size_t cap, size_t *len);
    /* Create only at a free path, write all bytes, flush to the card, and close.
     * An occupied path returns SAVES_FS_EXISTS. A failed write may leave a partial file. */
    SavesFsStatus (*writeNew)(void *user, const char *path, const uint8_t *buf, size_t len);
    /* An occupied destination must survive. Returns SAVES_FS_EXISTS (or IO) in that case. */
    SavesFsStatus (*renameFile)(void *user, const char *from, const char *to);
    SavesFsStatus (*removeFile)(void *user, const char *path);   /* File-only removal. */
    SavesFsStatus (*makeDir)(void *user, const char *path);      /* OK or EXISTS */
    /* E50: optional step hook (NULL = none, the default; a positional initializer that stops at makeDir keeps it NULL).
     * Called on the calling thread right after each step of a save has finished, with the step's name (see the step
     * list in qa/evidence/E50-save-commit-steps.md). It is the place for a timing line and for a pump that keeps the
     * sound fed. It must not start a save, must not block and must not touch the file system (it can run while the SD archive
     * and the file handle are open). Every savesFsPosix() and every field-by-field SavesFs setup must set step = NULL. */
    void (*step)(void *stepUser, const char *name);
    void *stepUser;
} SavesFs;

static inline void savesStepDone(const SavesFs *fs, const char *name)
{
    if (fs && fs->step) fs->step(fs->stepUser, name);
}

typedef enum {
    SAVES_OK = 0,
    SAVES_RECOVERED_TMP,      /* loaded complete .tmp, promotion may still be pending */
    SAVES_RECOVERED_BAK,      /* main missing/bad, previous save restored from .bak */
    SAVES_NOT_FOUND,          /* no save: start a new profile */
    SAVES_CORRUPT,            /* files exist, none valid (kept/archived, not deleted) */
    SAVES_NO_MEDIA,
    SAVES_FULL,
    SAVES_IO,
    SAVES_CATALOG_MISMATCH,  /* valid save bound to a different event catalog */
    SAVES_TIME_ATTACK_MISMATCH, /* conflicting Time Attack data at the destination */
    SAVES_CAR_CATALOG_MISMATCH, /* conflicting car unlock data at the destination */
    SAVES_ROUTE_CATALOG_MISMATCH /* conflicting route availability at the destination */
} SavesResult;

#define SAVES_PATH_MAX 160

typedef struct {
    char main[SAVES_PATH_MAX], tmp[SAVES_PATH_MAX], bak[SAVES_PATH_MAX], rejected[SAVES_PATH_MAX];
    char dir[SAVES_PATH_MAX];
} SavesPaths;

/* dir e.g. "sdmc:/3ds/msr", name "MSRSINGL.SAV".
 * A failed construction invalidates out for subsequent load/save calls. */
bool savesPaths(SavesPaths *out, const char *dir, const char *name);

SavesResult savesLoad(const SavesFs *fs, const SavesPaths *paths, SavesProfile *p, SavesSettings *s);
/* A foreign bound candidate stops loading before any backup or temporary-file repair. */
SavesResult savesLoadForCatalog(const SavesFs *fs, const SavesPaths *paths, uint64_t catalogId,
                               SavesProfile *p, SavesSettings *s);
/* Writes the already-prepared profile (call savesPrepareWrite first). */
SavesResult savesSave(const SavesFs *fs, const SavesPaths *paths, const SavesProfile *p, const SavesSettings *s);
/* For an unread profile: inspect without repairing and install only into a free primary name.
 * A usable or corrupt existing profile returns SAVES_IO and sets blocked. */
SavesResult savesSaveIfEmpty(const SavesFs *fs, const SavesPaths *paths, const SavesProfile *p,
                             const SavesSettings *s, bool *blocked);

/* F1: run before loading. If main, .tmp or .bak is a valid save bound to a catalog other than
 * catalogId, rename it (and any damaged sibling) to <name>.old<n>[.tmp|.bak], n the first unused
 * number. Nothing is removed, overwritten or rewritten. *set gets n, or 0 when nothing moved.
 * A card failure is returned and the files not yet moved stay where they are. */
#define SAVES_ASIDE_MAX 99
SavesResult savesSetAsideForeign(const SavesFs *fs, const SavesPaths *paths, uint64_t catalogId, int *set);
/* F1: for use when no live save exists. Read (only) the newest set-aside save that is bound to
 * exactly catalogId into p and s. Returns its set number, or 0 when there is none. */
int savesLoadAside(const SavesFs *fs, const SavesPaths *paths, uint64_t catalogId, SavesProfile *p, SavesSettings *s);

const char *savesResultName(SavesResult r);

/* POSIX I/O with exclusive renames on 3DS SDMC, macOS and Linux. */
void savesFsPosix(SavesFs *fs);

#ifdef __3DS__
/* Scope the native write and renames to one synchronous save. The archive opens on first use. */
typedef struct {
    uint64_t archive;
    bool opened;
    void (*step)(void *stepUser, const char *name);   /* E50: copied from the SavesFs by savesFsWithSdmcScope */
    void *stepUser;
} SavesSdmcScope;
SavesFs savesFsWithSdmcScope(const SavesFs *fs, SavesSdmcScope *scope);
void savesFsCloseSdmcScope(SavesSdmcScope *scope);
#endif

#endif
