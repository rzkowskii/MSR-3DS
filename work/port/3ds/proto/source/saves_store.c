#include "saves_store.h"
#include <stdio.h>
#include <string.h>

static uint8_t g_io[SAVES_FILE_MAX_BYTES + 16];  /* one save in flight at a time */
static uint8_t g_back[SAVES_FILE_MAX_BYTES + 16];
static SavesSettings g_settings;

bool savesPaths(SavesPaths *o, const char *dir, const char *name)
{
    if (!o) return false;
    if (!dir || !dir[0] || !name || !name[0]) {
        memset(o, 0, sizeof *o);
        return false;
    }
    int a = snprintf(o->dir, sizeof o->dir, "%s", dir);
    int b = snprintf(o->main, sizeof o->main, "%s/%s", dir, name);
    int c = snprintf(o->tmp, sizeof o->tmp, "%s/%s.tmp", dir, name);
    int d = snprintf(o->bak, sizeof o->bak, "%s/%s.bak", dir, name);
    int e = snprintf(o->rejected, sizeof o->rejected, "%s/%s.rejected", dir, name);
    if (a > 0 && (size_t)a < sizeof o->dir && b > 0 && (size_t)b < sizeof o->main
            && c > 0 && (size_t)c < sizeof o->tmp && d > 0 && (size_t)d < sizeof o->bak
            && e > 0 && (size_t)e < sizeof o->rejected) return true;
    memset(o, 0, sizeof *o);
    return false;
}

const char *savesResultName(SavesResult r)
{
    static const char *n[] = { "ok", "recovered-tmp", "recovered-bak", "not-found", "corrupt",
        "no-media", "full", "io", "catalog-mismatch", "time-attack-mismatch",
        "car-catalog-mismatch", "route-catalog-mismatch" };
    return (unsigned)r < sizeof n / sizeof n[0] ? n[r] : "?";
}

static SavesResult fsResult(SavesFsStatus s)
{
    switch (s) {
    case SAVES_FS_OK: return SAVES_OK;
    case SAVES_FS_NOMEDIA: return SAVES_NO_MEDIA;
    case SAVES_FS_FULL: return SAVES_FULL;
    default: return SAVES_IO;
    }
}

typedef enum { FILE_MISSING, FILE_VALID, FILE_INVALID, FILE_ERROR, FILE_FOREIGN,
    FILE_ATTACK_FOREIGN, FILE_CAR_FOREIGN, FILE_ROUTE_FOREIGN } FileState;

static FileState probe(const SavesFs *fs, const char *path, uint64_t catalogId, SavesProfile *p,
                       SavesSettings *s, SavesFsStatus *err)
{
    size_t len = 0;
    SavesFsStatus r = fs->readAll(fs->user, path, g_io, sizeof g_io, &len);
    *err = r;
    if (r == SAVES_FS_NOENT) return FILE_MISSING;
    if (r != SAVES_FS_OK) return FILE_ERROR;
    if (len > sizeof g_io) return FILE_INVALID;
    if (!s && catalogId) s = &g_settings;
    if (savesFileParse(g_io, len, true, p, s) != SAVES_PARSE_OK) return FILE_INVALID;
    if (catalogId && s->catalogId && s->catalogId != catalogId) return FILE_FOREIGN;
    return FILE_VALID;
}

static FileState probeForWrite(const SavesFs *fs, const char *path, const SavesSettings *settings,
                               SavesFsStatus *err)
{
    FileState state = probe(fs, path, settings->catalogId, NULL, &g_settings, err);
    if (state == FILE_VALID && g_settings.timeAttackCatalogId &&
        g_settings.timeAttackCatalogId != settings->timeAttackCatalogId) return FILE_ATTACK_FOREIGN;
    if (state == FILE_VALID && !savesCanReplaceCarCatalog(&g_settings, settings)) return FILE_CAR_FOREIGN;
    if (state == FILE_VALID && g_settings.routeCatalogId &&
        g_settings.routeCatalogId != settings->routeCatalogId) return FILE_ROUTE_FOREIGN;
    return state;
}

static SavesFsStatus exists(const SavesFs *fs, const char *path)
{
    uint8_t none[1];
    size_t len = 0;
    return fs->readAll(fs->user, path, none, 0, &len);
}

/* Move a damaged file to a free .rejected name; an earlier rejected file is never replaced.
 * name (SAVES_PATH_MAX) receives the name used. */
static SavesFsStatus reject(const SavesFs *fs, const SavesPaths *paths, const char *from, char *name)
{
    for (int i = 1; i <= SAVES_ASIDE_MAX; i++) {
        int n = i == 1 ? snprintf(name, SAVES_PATH_MAX, "%s", paths->rejected)
                       : snprintf(name, SAVES_PATH_MAX, "%s%d", paths->rejected, i);
        if (n <= 0 || n >= SAVES_PATH_MAX) break;
        SavesFsStatus r = exists(fs, name);
        if (r == SAVES_FS_NOENT) return fs->renameFile(fs->user, from, name);
        if (r != SAVES_FS_OK) return r;
    }
    return SAVES_FS_IO;
}

static SavesFsStatus promoteTemporary(const SavesFs *fs, const SavesPaths *paths, FileState main)
{
    if (main == FILE_INVALID) {
        char name[SAVES_PATH_MAX];
        SavesFsStatus r = reject(fs, paths, paths->main, name);
        if (r != SAVES_FS_OK) return r;
    }
    return fs->renameFile(fs->user, paths->tmp, paths->main);
}

/* Supplying output enables the usual boot repairs. Without output this only inspects. */
static SavesResult readProfile(const SavesFs *fs, const SavesPaths *paths, uint64_t catalogId, SavesProfile *p, SavesSettings *s,
                               FileState *temporary)
{
    SavesFsStatus err;
    static SavesProfile got;   /* AZ: 0x8404 B; static, the 3DS main stack is 32 KiB (one save op at a time) */
    SavesSettings *candidate = p ? &g_settings : NULL;
    FileState m = probe(fs, paths->main, catalogId, p ? &got : NULL, candidate, &err);
    if (m == FILE_ERROR) return fsResult(err);
    if (m == FILE_FOREIGN) return SAVES_CATALOG_MISMATCH;
    if (m == FILE_VALID) {
        if (p) { *p = got; *s = g_settings; }
        return SAVES_OK;
    }
    FileState t = probe(fs, paths->tmp, catalogId, p ? &got : NULL, candidate, &err);
    if (temporary) *temporary = t;
    if (t == FILE_ERROR) return fsResult(err);
    if (t == FILE_FOREIGN) return SAVES_CATALOG_MISMATCH;
    if (t == FILE_VALID) {
        /* Return the recovered state even if the card cannot promote it yet. */
        if (p) {
            promoteTemporary(fs, paths, m);
            *p = got; *s = g_settings;
        }
        return SAVES_RECOVERED_TMP;
    }
    FileState b = probe(fs, paths->bak, catalogId, p ? &got : NULL, candidate, &err);
    if (b == FILE_ERROR) return fsResult(err);
    if (b == FILE_FOREIGN) return SAVES_CATALOG_MISMATCH;
    if (b == FILE_VALID) {
        if (p) {
            char name[SAVES_PATH_MAX];
            if (m == FILE_INVALID) reject(fs, paths, paths->main, name);
            *p = got; *s = g_settings;
        }
        return SAVES_RECOVERED_BAK;
    }
    /* An incomplete .tmp alone is debris of an interrupted first save, not a save. */
    if (m == FILE_MISSING && b == FILE_MISSING) return SAVES_NOT_FOUND;
    return SAVES_CORRUPT;
}

SavesResult savesLoad(const SavesFs *fs, const SavesPaths *paths, SavesProfile *p, SavesSettings *s)
{
    return savesLoadForCatalog(fs, paths, 0, p, s);
}

SavesResult savesLoadForCatalog(const SavesFs *fs, const SavesPaths *paths, uint64_t catalogId,
                               SavesProfile *p, SavesSettings *s)
{
    if (!fs || !paths || !paths->dir[0] || !p || !s) return SAVES_IO;
    return readProfile(fs, paths, catalogId, p, s, NULL);
}

static SavesResult writeProfile(const SavesFs *fs, const SavesPaths *paths, const SavesProfile *p,
                                const SavesSettings *s, bool createOnly, bool *blocked)
{
    if (!fs || !paths || !paths->dir[0] || !p || !s) return SAVES_IO;
    FileState t = FILE_MISSING;
    if (createOnly) {
        SavesResult existing = readProfile(fs, paths, s->catalogId, NULL, NULL, &t);
        savesStepDone(fs, "probe-existing");
        switch (existing) {
        case SAVES_NOT_FOUND: break;
        case SAVES_CATALOG_MISMATCH:
            if (blocked) *blocked = true;
            return existing;
        case SAVES_NO_MEDIA: case SAVES_FULL: case SAVES_IO: return existing;
        default:
            if (blocked) *blocked = true;
            return SAVES_IO;
        }
    }
    static uint8_t file[SAVES_FILE_MAX_BYTES];
    size_t n = savesFileBuild(p, s, file, sizeof file);
    savesStepDone(fs, "build");
    if (!n) return SAVES_IO;
    SavesFsStatus err;
    FileState m = FILE_MISSING, b = FILE_MISSING;
    char rejectedAs[SAVES_PATH_MAX] = "";
    if (!createOnly) {
        m = probeForWrite(fs, paths->main, s, &err);
        savesStepDone(fs, "probe-main");
        if (m == FILE_ATTACK_FOREIGN) return SAVES_TIME_ATTACK_MISMATCH;
        if (m == FILE_CAR_FOREIGN) return SAVES_CAR_CATALOG_MISMATCH;
        if (m == FILE_ROUTE_FOREIGN) return SAVES_ROUTE_CATALOG_MISMATCH;
        if (m == FILE_ERROR) return fsResult(err);
        if (m == FILE_FOREIGN) return SAVES_CATALOG_MISMATCH;
        t = probeForWrite(fs, paths->tmp, s, &err);
        savesStepDone(fs, "probe-tmp");
        if (t == FILE_ATTACK_FOREIGN) return SAVES_TIME_ATTACK_MISMATCH;
        if (t == FILE_CAR_FOREIGN) return SAVES_CAR_CATALOG_MISMATCH;
        if (t == FILE_ROUTE_FOREIGN) return SAVES_ROUTE_CATALOG_MISMATCH;
        if (t == FILE_ERROR) return fsResult(err);
        if (t == FILE_FOREIGN) return SAVES_CATALOG_MISMATCH;
        /* An orphaned backup can carry a binding even when this write has none. */
        b = probeForWrite(fs, paths->bak, s, &err);
        savesStepDone(fs, "probe-bak");
        if (b == FILE_ATTACK_FOREIGN) return SAVES_TIME_ATTACK_MISMATCH;
        if (b == FILE_CAR_FOREIGN) return SAVES_CAR_CATALOG_MISMATCH;
        if (b == FILE_ROUTE_FOREIGN) return SAVES_ROUTE_CATALOG_MISMATCH;
        if (b == FILE_ERROR) return fsResult(err);
        if (b == FILE_FOREIGN) return SAVES_CATALOG_MISMATCH;
    }
    SavesFsStatus r = fs->makeDir(fs->user, paths->dir);
    if (r == SAVES_FS_NOENT) {
        /* F2: a missing parent (for example sdmc:/3ds on a fresh card) is created, then the folder is
         * tried again. Only the last folder decides; an error on a parent is not final. */
        for (size_t i = 1; paths->dir[i]; i++) {
            if (paths->dir[i] != '/' || paths->dir[i - 1] == '/' || paths->dir[i - 1] == ':') continue;
            char parent[SAVES_PATH_MAX];
            memcpy(parent, paths->dir, i); parent[i] = '\0';
            (void)fs->makeDir(fs->user, parent);
        }
        r = fs->makeDir(fs->user, paths->dir);
    }
    savesStepDone(fs, "mkdir");
    if (r != SAVES_FS_OK && r != SAVES_FS_EXISTS) return fsResult(r);
    if (!createOnly && m != FILE_VALID && t == FILE_VALID) {
        /* Preserve a recoverable temporary file before reusing its name. */
        r = promoteTemporary(fs, paths, m);
        savesStepDone(fs, "promote-tmp");
        if (r != SAVES_FS_OK) return fsResult(r);
        m = FILE_VALID;
        t = FILE_MISSING;
    }
    if (t != FILE_MISSING) {
        r = fs->removeFile(fs->user, paths->tmp);
        savesStepDone(fs, "remove-tmp");
        if (r != SAVES_FS_OK && r != SAVES_FS_NOENT) return fsResult(r);
    }
    /* 1. Create a new temporary file. A late occupant or failed write is left for recovery. */
    r = fs->writeNew(fs->user, paths->tmp, file, n);
    savesStepDone(fs, "write-tmp");
    if (r != SAVES_FS_OK) {
        if (createOnly && r == SAVES_FS_EXISTS && blocked) *blocked = true;
        return fsResult(r);
    }
    size_t len = 0;
    r = fs->readAll(fs->user, paths->tmp, g_back, sizeof g_back, &len);
    savesStepDone(fs, "readback");
    if (r != SAVES_FS_OK || len != n || memcmp(g_back, file, n))
        return r != SAVES_FS_OK ? fsResult(r) : SAVES_IO;
    /* 2. free the main name: a valid main becomes the backup, a bad one is archived */
    enum { MOVED_NONE, MOVED_BAK, MOVED_REJECTED } moved = MOVED_NONE;
    if (m == FILE_VALID) {
        char damaged[SAVES_PATH_MAX];
        r = b == FILE_INVALID ? reject(fs, paths, paths->bak, damaged) : fs->removeFile(fs->user, paths->bak);
        savesStepDone(fs, "remove-bak");
        if (r != SAVES_FS_OK && r != SAVES_FS_NOENT) return fsResult(r);
        r = fs->renameFile(fs->user, paths->main, paths->bak);
        savesStepDone(fs, "rename-main-bak");
        if (r != SAVES_FS_OK) return fsResult(r);
        moved = MOVED_BAK;
    } else if (m == FILE_INVALID) {
        r = reject(fs, paths, paths->main, rejectedAs);
        savesStepDone(fs, "reject-main");
        if (r != SAVES_FS_OK) return fsResult(r);
        moved = MOVED_REJECTED;
    }
    /* 3. the new file takes the free name (never a rename onto an existing file) */
    r = fs->renameFile(fs->user, paths->tmp, paths->main);
    savesStepDone(fs, "rename-tmp-main");
    if (r != SAVES_FS_OK) {
        if (createOnly && r == SAVES_FS_EXISTS && blocked) *blocked = true;
        if (moved == MOVED_BAK) fs->renameFile(fs->user, paths->bak, paths->main);
        else if (moved == MOVED_REJECTED) fs->renameFile(fs->user, rejectedAs, paths->main);
        return fsResult(r);   /* .tmp kept: a later load can still promote it */
    }
    return SAVES_OK;
}

/* Same order as the load: main, interrupted write, backup. */
static const char *const asideSuffix[3] = { "", ".tmp", ".bak" };

static bool asideName(char *out, const SavesPaths *paths, int set, int slot)
{
    int n = snprintf(out, SAVES_PATH_MAX, "%s.old%d%s", paths->main, set, asideSuffix[slot]);
    return n > 0 && n < SAVES_PATH_MAX;
}

/* First set number with none of its three names in use, or 0 with *err set. */
static int freeSet(const SavesFs *fs, const SavesPaths *paths, SavesFsStatus *err)
{
    for (int set = 1; set <= SAVES_ASIDE_MAX; set++) {
        bool used = false;
        for (int slot = 0; slot < 3 && !used; slot++) {
            char name[SAVES_PATH_MAX];
            if (!asideName(name, paths, set, slot)) { *err = SAVES_FS_IO; return 0; }
            SavesFsStatus r = exists(fs, name);
            if (r != SAVES_FS_OK && r != SAVES_FS_NOENT) { *err = r; return 0; }
            used = r == SAVES_FS_OK;
        }
        if (!used) return set;
    }
    *err = SAVES_FS_IO;
    return 0;
}

SavesResult savesSetAsideForeign(const SavesFs *fs, const SavesPaths *paths, uint64_t catalogId, int *set)
{
    if (set) *set = 0;
    if (!fs || !paths || !paths->dir[0] || !set) return SAVES_IO;
    if (!catalogId) return SAVES_OK;
    const char *const live[3] = { paths->main, paths->tmp, paths->bak };
    FileState state[3];
    SavesFsStatus err = SAVES_FS_OK;
    bool foreign = false;
    for (int i = 0; i < 3; i++) {
        state[i] = probe(fs, live[i], catalogId, NULL, &g_settings, &err);
        if (state[i] == FILE_ERROR) return fsResult(err);
        foreign = foreign || state[i] == FILE_FOREIGN;
    }
    if (!foreign) return SAVES_OK;
    int n = freeSet(fs, paths, &err);
    if (!n) return fsResult(err);
    /* Primary last: after a power cut it still reports the mismatch, and it lands in the newest set. */
    for (int i = 2; i >= 0; i--) {
        if (state[i] != FILE_FOREIGN && state[i] != FILE_INVALID) continue;
        char name[SAVES_PATH_MAX];
        if (!asideName(name, paths, n, i)) return SAVES_IO;
        err = fs->renameFile(fs->user, live[i], name);
        if (err != SAVES_FS_OK) return fsResult(err);
        *set = n;
    }
    return SAVES_OK;
}

int savesLoadAside(const SavesFs *fs, const SavesPaths *paths, uint64_t catalogId, SavesProfile *p, SavesSettings *s)
{
    if (!fs || !paths || !paths->dir[0] || !p || !s || !catalogId) return 0;
    SavesFsStatus err = SAVES_FS_OK;
    int end = freeSet(fs, paths, &err);
    static SavesProfile got;
    for (int set = end - 1; set >= 1; set--) {
        for (int slot = 0; slot < 3; slot++) {
            char name[SAVES_PATH_MAX];
            if (!asideName(name, paths, set, slot)) return 0;
            if (probe(fs, name, catalogId, &got, &g_settings, &err) != FILE_VALID ||
                g_settings.catalogId != catalogId) continue;
            *p = got;
            *s = g_settings;
            return set;
        }
    }
    return 0;
}

SavesResult savesSave(const SavesFs *fs, const SavesPaths *paths, const SavesProfile *p, const SavesSettings *s)
{
    return writeProfile(fs, paths, p, s, false, NULL);
}

SavesResult savesSaveIfEmpty(const SavesFs *fs, const SavesPaths *paths, const SavesProfile *p,
                             const SavesSettings *s, bool *blocked)
{
    if (blocked) *blocked = false;
    return writeProfile(fs, paths, p, s, true, blocked);
}
