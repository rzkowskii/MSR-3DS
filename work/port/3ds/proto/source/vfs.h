/* Read-only virtual file layer for the pack archive (<pack root>/msr.vpak, VPAK2 or VPAK3; tools/vpak.py documents it).
 *
 * The Makefile adds `-include vfs.h` to every 3DS build, so every fopen()/stat() in the game that names a path under
 * `<pack root>/circuits/` or `<pack root>/vehicles/` is served from the archive when it holds that entry, and from the
 * loose file otherwise. No game source needs editing. Paths outside those two trees, write modes, and a missing or
 * damaged archive all behave exactly like the plain libc call.
 *
 * Files are stored as chunks shared between circuits; a file is a short list of "runs" (consecutive chunks that are also
 * consecutive in the archive). Reads are mapped to runs and coalesced, so streaming a large file is one SD request per
 * run (or per stdio buffer), not one per chunk. The fan-out table uses 16 KiB.
 * Each mount can also remember up to 2,048 recently used records and 64 short run lists. */
#ifndef MSR_VFS_H
#define MSR_VFS_H
/* The system headers must be seen before the macros below, or the libc prototypes themselves would be rewritten.
 * route.c selects _GNU_SOURCE (for fopencookie) before its own #include <stdio.h>, which is too late once this header
 * has pulled stdio.h in, so the 3DS build defines it here, first. */
#if defined(__3DS__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE 1
#endif
#include <stdio.h>
#include <sys/stat.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VFS_ARCHIVE_NAME "msr.vpak"

typedef struct {
	unsigned archiveOpens;  /* archive file opens (a mount is opened once and kept) */
	unsigned lookups;       /* index lookups that reached the archive */
	unsigned hits;          /* lookups that found an entry */
	unsigned served;        /* FILE objects handed out from the archive */
	unsigned badArchives;   /* archives rejected as damaged (treated as absent, logged) */
	unsigned transientFailures; /* mounts that failed on a read error or low memory (retried on the next lookup) */
	unsigned lookupErrors;  /* index reads that failed after a good mount */
	unsigned dataReads;     /* read requests made to the archive for file data (not index reads) */
	unsigned long long dataBytes; /* bytes those requests returned */
	unsigned maxRead;       /* longest single data request, which is how long the archive lock is held at most */
	unsigned runTableReads; /* run tables loaded for files that are split into several runs */
	unsigned indexReads;    /* index bucket or record reads after mounting */
	unsigned long long indexBytes; /* bytes requested for those reads */
	unsigned archiveVersion; /* mounted format, 0 for a loose pack */
	unsigned indexHits;     /* lookups served by a cached record or group */
	unsigned runTableHits;  /* short run lists reused, still checked before opening */
} VfsStats;

typedef enum { VFS_UNKNOWN = 0, VFS_READY, VFS_ABSENT, VFS_BAD } VfsMountState;

/* Drop-in replacements; the macros below route the game's calls here. */
FILE *vfs_fopen(const char *path, const char *mode);
int vfs_stat(const char *path, struct stat *st);
/* fstat(fileno(f)) on a FILE served from the archive: vfs_fileno returns a private negative descriptor for it (real
 * files keep their real descriptor) and vfs_fstat understands that descriptor. */
int vfs_fileno(FILE *file);
int vfs_fstat(int fd, struct stat *st);

/* Every mount outcome (mounted, absent, rejected as damaged, read error) and the first index read error of a mount is
 * logged: with diagLog on the console (when `__3DS__` is defined), otherwise through this hook. A hook set here replaces
 * diagLog. It is called without the archive lock held and must not open files under circuits/ or vehicles/. */
typedef void (*VfsLogFn)(const char *line);
void vfs_set_log(VfsLogFn fn);

/* Host tests: force the pack root ("dir/", archive at "dir/msr.vpak"). NULL derives it from each path. */
void vfs_set_root(const char *root);
/* Close the cached archive. Files already served from it fail with EIO afterwards. */
void vfs_reset(void);
void vfs_get_stats(VfsStats *out);
VfsMountState vfs_mount_state(void);
/* Number of runs of an open served file (0 when `file` is not served from the archive). */
unsigned vfs_file_runs(FILE *file);

#ifdef __cplusplus
}
#endif

#ifndef VFS_NO_REDIRECT
#define fopen(path, mode) vfs_fopen(path, mode)
/* Function-like on purpose: `struct stat` is unaffected. Spell a call (fopen)(...) to reach the real libc function. */
#define stat(path, buf) vfs_stat(path, buf)
#undef fileno
#define fileno(file) vfs_fileno(file)
#define fstat(fd, buf) vfs_fstat(fd, buf)
#endif
#endif
