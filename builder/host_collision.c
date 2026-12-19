/* Keep the console's collision reader unchanged. Python supplies UTF-8 paths,
 * which the Windows CRT needs as wide strings for non-ASCII folder names. */
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <stdio.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <errno.h>
#include <wchar.h>

static wchar_t *native_path(const char *name)
{
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name, -1, NULL, 0);
    if (!n) { errno = EINVAL; return NULL; }
    wchar_t *out = malloc(sizeof(*out) * n);
    if (!out) { errno = ENOMEM; return NULL; }
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name, -1, out, n) != n) {
        free(out);
        errno = EINVAL;
        return NULL;
    }
    return out;
}

static FILE *open_grid(const char *path, const char *mode)
{
    if (strcmp(mode, "rb") != 0) { errno = EINVAL; return NULL; }
    wchar_t *w = native_path(path);
    if (!w) return NULL;
    FILE *f = _wfopen(w, L"rb");
    int saved = errno;
    free(w);
    errno = saved;
    return f;
}

static int stat_grid(const char *path, struct stat *entry)
{
    (void)entry; /* assetPacketOpen only checks the return value and errno. */
    wchar_t *w = native_path(path);
    if (!w) return -1;
    struct _stat64 info;
    int result = _wstat64(w, &info);
    int saved = errno;
    free(w);
    errno = saved;
    return result;
}
#define fopen open_grid
#define lstat stat_grid
#endif

#include "../work/port/3ds/proto/source/collision.c"
