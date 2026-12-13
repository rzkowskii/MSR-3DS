/* Save filesystem backend. Use native no-replace operations for renames. */
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE
#elif defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include "saves_store.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#if defined(__3DS__)
#include <3ds.h>
#elif defined(__linux__)
#include <linux/fs.h>
#include <sys/syscall.h>
#endif

static SavesFsStatus fromErrno(int e)
{
    switch (e) {
    case ENOENT: return SAVES_FS_NOENT;
    case EEXIST: return SAVES_FS_EXISTS;
    case ENOSPC: return SAVES_FS_FULL;
#ifdef EDQUOT
    case EDQUOT: return SAVES_FS_FULL;
#endif
    case ENODEV: case ENXIO: return SAVES_FS_NOMEDIA;
    default: return SAVES_FS_IO;
    }
}

static SavesFsStatus readAll(void *u, const char *path, uint8_t *buf, size_t cap, size_t *len)
{
    (void)u;
    if (!len || (!buf && cap)) return SAVES_FS_IO;
    /* Opening a host FIFO must not wait for a writer before fstat can reject it. */
    int fd = open(path, O_RDONLY | O_NONBLOCK);
    struct stat st;
    if (fd < 0) {
        if (errno != ENOENT) return fromErrno(errno);
        /* libctru may report ENOENT when opening an existing directory as a file.
         * On a host, lstat also distinguishes a dangling link from an absent path. */
#ifdef __3DS__
        if (stat(path, &st) == 0) return SAVES_FS_IO;
#else
        if (lstat(path, &st) == 0) return SAVES_FS_IO;
#endif
        return fromErrno(errno);
    }

    int error = 0;
    size_t size = 0;
    if (fstat(fd, &st) != 0) error = errno;
    else if (!S_ISREG(st.st_mode) || st.st_size < 0 || (uintmax_t)st.st_size > SIZE_MAX) error = EIO;
    else {
        size = (size_t)st.st_size;
        size_t limit = size < cap ? size : cap;
        for (size_t n = 0; n < limit;) {
            size_t request = limit - n;
            if (request > INT_MAX) request = INT_MAX;
            ssize_t bytes = read(fd, buf + n, request);
            if (bytes < 0 && errno == EINTR) continue;
            if (bytes <= 0) { error = bytes < 0 ? errno : EIO; break; }
            n += (size_t)bytes;
        }
        if (!error) {
            if (fstat(fd, &st) != 0) error = errno;
            else if (st.st_size < 0 || (uintmax_t)st.st_size != size) error = EIO;
        }
    }

    if (close(fd) != 0 && !error) error = errno;
    /* Once opened, an ENOENT from read, metadata or close is a failed read. */
    if (error) return error == ENOENT ? SAVES_FS_IO : fromErrno(error);
    *len = size;
    return SAVES_FS_OK;
}

#ifdef __3DS__
static bool makeSdmcPath(const char *name, uint16_t path[SAVES_PATH_MAX])
{
    if (strncmp(name, "sdmc:/", 6) != 0) return false;
    ssize_t units = utf8_to_utf16(path, (const uint8_t *)name + 5, SAVES_PATH_MAX - 1);
    if (units <= 1 || units >= SAVES_PATH_MAX) return false;
    path[units] = 0;
    return true;
}

static SavesFsStatus fromSdmcResult(Result result)
{
    /* Recognize the common descriptions and the SDMC codes in libctru's errno table. */
    if (R_DESCRIPTION(result) == RD_ALREADY_EXISTS || (uint32_t)result == UINT32_C(0x082044be))
        return SAVES_FS_EXISTS;
    if (R_DESCRIPTION(result) == RD_NOT_FOUND || (uint32_t)result == UINT32_C(0xc8804478) ||
        (uint32_t)result == UINT32_C(0xc92044fa)) return SAVES_FS_NOENT;
    if ((uint32_t)result == UINT32_C(0x086044d2)) return SAVES_FS_FULL;
    return R_SUCCEEDED(result) && R_SUMMARY(result) == RS_SUCCESS ? SAVES_FS_OK : SAVES_FS_IO;
}

static SavesFsStatus acquireSdmc(SavesSdmcScope *scope)
{
    if (scope->opened) return SAVES_FS_OK;
    SavesFsStatus status = fromSdmcResult(FSUSER_OpenArchive(&scope->archive, ARCHIVE_SDMC,
                                                            fsMakePath(PATH_EMPTY, "")));
    scope->opened = status == SAVES_FS_OK;
    return status;
}

void savesFsCloseSdmcScope(SavesSdmcScope *scope)
{
    if (!scope->opened) return;
    FSUSER_CloseArchive(scope->archive);
    scope->opened = false;
}

static void scopeStep(const SavesSdmcScope *scope, const char *name)
{
    if (scope->step) scope->step(scope->stepUser, name);
}

static SavesFsStatus writeNewScoped(void *user, const char *path, const uint8_t *buf, size_t len)
{
    SavesSdmcScope *scope = user;
    uint16_t name[SAVES_PATH_MAX];
    if (!makeSdmcPath(path, name) || (size_t)(u32)len != len) return SAVES_FS_IO;
    SavesFsStatus status = acquireSdmc(scope);
    scopeStep(scope, "sdmc-open-archive");
    if (status != SAVES_FS_OK) return status;

    FS_Path file = fsMakePath(PATH_UTF16, name);
    /* Check the native result before opening. An existing name can be informational. */
    status = fromSdmcResult(FSUSER_CreateFile(scope->archive, file, 0, 0));
    scopeStep(scope, "sdmc-create");
    Handle handle;
    if (status == SAVES_FS_OK)
        status = fromSdmcResult(FSUSER_OpenFile(&handle, scope->archive, file, FS_OPEN_WRITE, 0));
    scopeStep(scope, "sdmc-open");
    if (status == SAVES_FS_OK) {
        u32 written = 0;
        if (len) status = fromSdmcResult(FSFILE_Write(handle, &written, 0, buf, (u32)len, FS_WRITE_UPDATE_TIME));
        scopeStep(scope, "sdmc-write");
        if (status == SAVES_FS_OK && (size_t)written != len) status = SAVES_FS_FULL;
        if (status == SAVES_FS_OK) status = fromSdmcResult(FSFILE_Flush(handle));
        scopeStep(scope, "sdmc-flush");
        Result closed = FSFILE_Close(handle);
        scopeStep(scope, "sdmc-close");
        if (R_FAILED(closed)) svcCloseHandle(handle);
        if (status == SAVES_FS_OK) status = fromSdmcResult(closed);
    }
    return status;
}

static SavesFsStatus renameScoped(void *user, const char *from, const char *to)
{
    SavesSdmcScope *scope = user;
    uint16_t source[SAVES_PATH_MAX], destination[SAVES_PATH_MAX];
    if (!makeSdmcPath(from, source) || !makeSdmcPath(to, destination)) return SAVES_FS_IO;
    SavesFsStatus status = acquireSdmc(scope);
    if (status != SAVES_FS_OK) return status;
    /* sdmc's libc rename deletes an occupied destination before retrying. */
    return fromSdmcResult(FSUSER_RenameFile(scope->archive, fsMakePath(PATH_UTF16, source),
                                          scope->archive, fsMakePath(PATH_UTF16, destination)));
}
#endif

static SavesFsStatus writeNew(void *u, const char *path, const uint8_t *buf, size_t len)
{
    (void)u;
#ifdef __3DS__
    SavesSdmcScope scope = {0};
    SavesFsStatus status = writeNewScoped(&scope, path, buf, len);
    savesFsCloseSdmcScope(&scope);
    return status;
#else
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (fd < 0) return fromErrno(errno);
    FILE *f = fdopen(fd, "wb");
    if (!f) {
        int error = errno;
        close(fd);
        return fromErrno(error);
    }
    size_t n = fwrite(buf, 1, len, f);
    int error = n == len ? 0 : (errno ? errno : ENOSPC);
    if (!error && fflush(f) != 0) error = errno ? errno : EIO;
    if (!error && fsync(fd) != 0) error = errno ? errno : EIO;
    if (fclose(f) != 0 && !error) error = errno ? errno : EIO;
    return error ? fromErrno(error) : SAVES_FS_OK;
#endif
}

static SavesFsStatus renameFile(void *u, const char *from, const char *to)
{
    (void)u;
#if defined(__3DS__)
    SavesSdmcScope scope = {0};
    SavesFsStatus status = renameScoped(&scope, from, to);
    savesFsCloseSdmcScope(&scope);
    return status;
#elif defined(__APPLE__) && defined(RENAME_EXCL)
    return renamex_np(from, to, RENAME_EXCL) == 0 ? SAVES_FS_OK : fromErrno(errno);
#elif defined(__linux__) && defined(SYS_renameat2) && defined(RENAME_NOREPLACE)
    return syscall(SYS_renameat2, AT_FDCWD, from, AT_FDCWD, to, RENAME_NOREPLACE) == 0
        ? SAVES_FS_OK : fromErrno(errno);
#else
    (void)from;
    (void)to;
    return SAVES_FS_IO;
#endif
}

static SavesFsStatus removeFile(void *u, const char *path)
{
    (void)u;
    return unlink(path) == 0 ? SAVES_FS_OK : fromErrno(errno);
}

static SavesFsStatus makeDir(void *u, const char *path)
{
    (void)u;
    return mkdir(path, 0777) == 0 ? SAVES_FS_OK : fromErrno(errno);
}

void savesFsPosix(SavesFs *fs)
{
    if (!fs) return;
    fs->user = NULL;
    fs->readAll = readAll;
    fs->writeNew = writeNew;
    fs->renameFile = renameFile;
    fs->removeFile = removeFile;
    fs->makeDir = makeDir;
    fs->step = NULL;   /* E73: callers declare `SavesFs fs;` without an initializer; a stale pointer here would be called */
    fs->stepUser = NULL;
}

#ifdef __3DS__
SavesFs savesFsWithSdmcScope(const SavesFs *fs, SavesSdmcScope *scope)
{
    SavesFs scoped = *fs;
    *scope = (SavesSdmcScope){0};
    scope->step = fs->step;
    scope->stepUser = fs->stepUser;
    if (!fs->user && fs->readAll == readAll && fs->writeNew == writeNew &&
        fs->renameFile == renameFile && fs->removeFile == removeFile && fs->makeDir == makeDir) {
        scoped.user = scope;
        scoped.writeNew = writeNewScoped;
        scoped.renameFile = renameScoped;
    }
    return scoped;
}
#endif
