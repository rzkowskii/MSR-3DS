/* Pack archive reader (VPAK2 and VPAK3). See vfs.h and tools/vpak.py (the writer; it documents the format).
 *
 * Layout recap (little-endian): 64-byte header {magic, version, chunkSize, entryCount, multiRunCount, chunkCount,
 * dataEnd, indexOffset, totalSize, 3 reserved words, crc32 of the first 60 bytes}; the distinct data chunks from byte
 * 64 to dataEnd; at indexOffset a fan-out table of 4097 u32 (record counts below each bucket), then
 * entryCount 24-byte records {u64 pathHash, u32 size, u32 crc32, u32 a, u32 b} sorted within buckets by the full 64-bit
 * FNV-1a hash of the pack-relative path, then multiRunCount 8-byte runs {u32 fileOffset, u32 dataOffset}. A directory record has size
 * 0xFFFFFFFF. A file with b == 1 is one contiguous run starting at data offset a; with b >= 2 its runs are
 * run[a .. a+b). Trailing sections (index CRC, path names for tools) are never read here.
 *
 * Open-file budget: one archive descriptor per mounted pack root is held open for the whole run (normally one). Every
 * served FILE shares it (each read does lseek + read under a lock), so any number of pack files can be open without
 * using more SD handles. The lock is never held for more than VFS_SLICE bytes of SD I/O at a time, so a background
 * thread (music streaming) that needs an archived file is not stalled behind a multi-megabyte texture read.
 *
 * Failure handling: an archive whose contents are wrong (bad magic, CRC, size, index) is rejected once and the game
 * falls back to loose files; a read error or out-of-memory while mounting is NOT remembered (the next path lookup
 * tries again). Every mount outcome, and the first index read error of a mount, is written to the diagnostic log
 * (diagLog on the console, the hook set with vfs_set_log elsewhere), so a bad archive shows up in msr.log instead
 * of as circuits that silently go missing.
 *
 * RAM: the 16 KiB fan-out table and optional 57 KiB cache of recent index records and short run lists.
 * Per open file a small record and, for files split into several runs, their run table
 * (8 bytes per run); small reads (stdio's default buffer) are served from a 16 KB read-ahead window allocated on the
 * first small read. Whole-archive indexes are never loaded. */
#include <stdio.h>
#include <sys/stat.h>
#include <sys/types.h>
#include "vfs.h"
#ifdef MSR_ROMFS
#include "image_path.h"
#endif
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifdef __3DS__
#include <3ds/svc.h>
#include <3ds/synchronization.h>
#include "diag.h"
static LightLock g_lock;
static void __attribute__((constructor)) vfsLockInit(void) { LightLock_Init(&g_lock); }
#define VFS_LOCK() LightLock_Lock(&g_lock)
#define VFS_UNLOCK() LightLock_Unlock(&g_lock)
#define VFS_YIELD() svcSleepThread(0)
#else
#include <pthread.h>
#include <sched.h>
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
#define VFS_LOCK() pthread_mutex_lock(&g_lock)
#define VFS_UNLOCK() pthread_mutex_unlock(&g_lock)
#define VFS_YIELD() sched_yield()
#endif

/* Call the real libc functions from here. */
#undef fopen
#undef stat
#undef fstat
#undef fileno

#define VPAK_HEADER_BYTES 64u
#define VPAK_VERSION 2u
#define VPAK_GROUPED_VERSION 3u
#define VPAK_GROUPED_MAGIC "MSRVPAK3"
#define VPAK_FANOUT_BITS 12
#define VPAK_FANOUT_SLOTS (1u << VPAK_FANOUT_BITS)
#define VPAK_FANOUT_BYTES (4u * (VPAK_FANOUT_SLOTS + 1u))
#define VPAK_RECORD_BYTES 24u
#define VPAK_RUN_BYTES 8u
#define VPAK_DIR_SIZE 0xFFFFFFFFu
#define VPAK_MAX_ENTRIES (1u << 22)
#define VPAK_MAX_RUNS_PER_FILE (1u << 16)
#define VPAK_BULK_RECORDS 2048u   /* buckets up to this size are read with a single request */
#define VFS_KEY_MAX 256
#define VFS_READAHEAD 16384u      /* window for streaming or random access */
#define VFS_SMALL_FILE (132u * 1024u) /* up to a 128 KiB texture plus its header */
#define VFS_DIRECT_MIN 8192u      /* reads at least this big go straight to the archive */
#define VFS_SLICE (256u * 1024u)  /* longest single archive request; the lock is released between slices */
#define VFS_NOTE 400
#define VFS_PREFIX_MAX 192

/* PACK.txt checks a file before its loader opens it, and often the frontend
 * has just probed it too. Cache only metadata belonging to this read-only
 * mount. Keep using the file descriptor for all contents and CRC checks. */
enum { HOT_ENTRIES = 2048, HOT_LISTS = 64, HOT_RUNS = 16 };
typedef struct {
	uint32_t first, count;
	uint8_t data[HOT_RUNS * VPAK_RUN_BYTES];
} RecentList;
/* Spend the same record space on VPAK3 groups as on VPAK2 single
 * entries. A larger bucket or a failed allocation uses the disk path. */
enum { HOT_GROUPS = 2, GROUP_ENTRIES = HOT_ENTRIES / HOT_GROUPS };
typedef struct {
	uint32_t key[HOT_GROUPS], next;
	uint8_t data[HOT_GROUPS][GROUP_ENTRIES * VPAK_RECORD_BYTES];
} RecentGroups;
typedef struct {
	union {
		uint8_t records[HOT_ENTRIES][VPAK_RECORD_BYTES];
		RecentGroups groups;
	};
	RecentList lists[HOT_LISTS];
} RecentIndex;

typedef struct Mount {
	VfsMountState state;
	char prefix[VFS_PREFIX_MAX];
	size_t prefixLength;
	int fd;
	int refs;                /* served files (and lookups in flight) that use this mount */
	int retired;             /* no longer the current mount: freed when the last reference goes */
	unsigned attempts;       /* consecutive transient mount failures for this prefix (state VFS_UNKNOWN) */
	int lookupErrorLogged;
	int grouped;
	uint64_t indexOffset, runsOffset, totalSize;
	uint32_t entryCount, runCount, dataEnd;
	uint32_t *fanout;
	RecentIndex *recent;
} Mount;

typedef struct {
	uint32_t size, crc, a, b;
	int isDirectory;
	Mount *mount;            /* referenced; the caller releases it (or hands it to a Served) */
} Entry;

typedef struct { uint32_t fileOffset, dataOffset; } Run;

typedef struct Served {
	struct Served *next;
	FILE *file;
	Mount *mount;            /* referenced */
	int id;
	int64_t position;
	uint32_t size;
	Run single;           /* the one run of an unsplit file */
	Run *runs;            /* &single, or a malloc'd table */
	uint32_t runCount, cursor;
	unsigned char *cache; /* read-ahead window */
	uint32_t cacheStart, cacheLength, cacheCapacity;
} Served;

static Mount *g_current;   /* the mount for the pack root last used; NULL until the first archived path is looked up */
static char g_root[VFS_PREFIX_MAX];
static int g_rootForced;
static VfsStats g_stats;
static VfsLogFn g_logHook;
static Served *g_served;   /* every FILE currently served from the archive */
static int g_nextId = 1;
#define VFS_FD_BASE (-1000)   /* descriptor of served file n is VFS_FD_BASE - n */

static const char *const kTrees[] = { "circuits", "vehicles" };   /* the top-level directories vpak.py archives */
#define TREE_COUNT (sizeof kTrees / sizeof kTrees[0])

#ifdef __LARGE64_FILES
typedef _fpos64_t VfsPos;
#else
typedef fpos_t VfsPos;
#endif
#ifdef _READ_WRITE_BUFSIZE_TYPE
typedef _READ_WRITE_BUFSIZE_TYPE VfsLength;
#else
typedef int VfsLength;
#endif

static uint32_t le32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t le64(const uint8_t *p) { return le32(p) | (uint64_t)le32(p + 4) << 32; }

static uint32_t crc32Bytes(const uint8_t *p, size_t n)
{
	uint32_t crc = 0xFFFFFFFFu;
	while (n--) {
		crc ^= *p++;
		for (int bit = 0; bit < 8; bit++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
	}
	return ~crc;
}

/* VPAK2 uses the high 12 bits of the path hash. VPAK3 takes the low
 * 12 bits of the prefix hash so adjacent circuit numbers stay distinct.
 * Match tools/vpak.py index_bucket for directories and files alike. */
static uint64_t pathHash(const char *s, int grouped, unsigned *bucket)
{
	uint64_t h = 14695981039346656037ull;
	unsigned components = grouped ? (*s == 'v' ? 3u : 2u) : 0u;
	for (; *s; s++) {
		if (*s == '/' && components) {
			components--;
			if (!components) *bucket = (unsigned)h & (VPAK_FANOUT_SLOTS - 1u);
		}
		h = (h ^ (unsigned char)*s) * 1099511628211ull;
	}
	if (!grouped) *bucket = (unsigned)(h >> (64 - VPAK_FANOUT_BITS));
	else if (components) *bucket = (unsigned)h & (VPAK_FANOUT_SLOTS - 1u);
	return h;
}

void vfs_set_log(VfsLogFn fn)
{
	VFS_LOCK();
	g_logHook = fn;
	VFS_UNLOCK();
}

/* Writes one diagnostic line. Called with the lock released. The sinks only write files outside circuits/ and vehicles/,
 * so they cannot re-enter this layer. */
static void vfsLog(const char *line)
{
	if (!line[0]) return;
	VfsLogFn hook = g_logHook;
	if (hook) hook(line);
#ifdef __3DS__
	else diagLog("%s", line);
#endif
}

/* Reads from a mounted archive; the lock is held. */
static int readAt(const Mount *m, uint64_t offset, void *buffer, size_t length)
{
	if (m->fd < 0 || offset > (uint64_t)INT64_MAX || lseek(m->fd, (off_t)offset, SEEK_SET) < 0) return -1;
	uint8_t *out = buffer;
	while (length) {
		ssize_t got = read(m->fd, out, length);
		if (got < 0 && errno == EINTR) continue;
		if (got < 0) return -1;
		if (got == 0) { errno = EIO; return -1; }
		out += got;
		length -= (size_t)got;
	}
	return 0;
}

static void mountFree(Mount *m)
{
	if (m->fd >= 0) close(m->fd);
	free(m->fanout);
	free(m->recent);
	free(m);
}

/* Drops the archive handle and index of a mount. Files served from it fail with EIO from now on. Lock held. */
static void mountKill(Mount *m)
{
	if (m->fd >= 0) close(m->fd);
	free(m->fanout);
	m->fd = -1;
	m->fanout = NULL;
	free(m->recent);
	m->recent = NULL;
	m->state = VFS_UNKNOWN;
}

static void mountRelease(Mount *m)   /* lock held */
{
	if (--m->refs == 0 && m->retired) mountFree(m);
}

/* Detaches the current mount; it lives on (open, readable) until its last served file closes, unless `kill`. Lock held. */
static void dropCurrent(int kill)
{
	Mount *m = g_current;
	g_current = NULL;
	if (!m) return;
	if (kill) mountKill(m);
	m->retired = 1;
	if (m->refs == 0) mountFree(m);
}

typedef enum { MOUNT_OK = 0, MOUNT_INVALID, MOUNT_TRANSIENT } MountResult;

/* Reads and checks the header, index framing and fan-out table of the archive open on m->fd. */
static MountResult validateMount(Mount *m, const char **why)
{
	uint8_t header[VPAK_HEADER_BYTES];
	off_t fileSize = lseek(m->fd, 0, SEEK_END);
	if (fileSize < 0) { *why = "cannot get the file size"; return MOUNT_TRANSIENT; }
	if (fileSize < (off_t)VPAK_HEADER_BYTES) { *why = "shorter than its header"; return MOUNT_INVALID; }
	if (readAt(m, 0, header, sizeof header) != 0) { *why = "header read failed"; return MOUNT_TRANSIENT; }
	m->grouped = !memcmp(header, VPAK_GROUPED_MAGIC, 8) && le32(header + 8) == VPAK_GROUPED_VERSION;
	if (!m->grouped && (memcmp(header, "MSRVPAK2", 8) || le32(header + 8) != VPAK_VERSION)) {
		*why = "expected MSRVPAK2 or " VPAK_GROUPED_MAGIC;
		return MOUNT_INVALID;
	}
	if (le32(header + 60) != crc32Bytes(header, 60)) { *why = "header checksum mismatch"; return MOUNT_INVALID; }
	uint32_t chunk = le32(header + 12);
	m->entryCount = le32(header + 16);
	m->runCount = le32(header + 20);
	m->dataEnd = le32(header + 28);
	m->indexOffset = le64(header + 32);
	m->totalSize = le64(header + 40);
	/* The file ends exactly where the header says (truncation check); the index lies after the data. indexOffset is
	 * compared with the file size before any sum that includes it, so a huge value cannot wrap the check. */
	if (m->totalSize != (uint64_t)fileSize) { *why = "size differs from the header (truncated or padded)"; return MOUNT_INVALID; }
	if (!chunk || (chunk & (chunk - 1)) || m->entryCount > VPAK_MAX_ENTRIES || m->dataEnd < VPAK_HEADER_BYTES ||
	    m->indexOffset < m->dataEnd || (m->indexOffset & 15u) || m->indexOffset > m->totalSize) {
		*why = "bad header fields";
		return MOUNT_INVALID;
	}
	uint64_t indexBytes = VPAK_FANOUT_BYTES + (uint64_t)m->entryCount * VPAK_RECORD_BYTES +
	                      (uint64_t)m->runCount * VPAK_RUN_BYTES + 12u;
	if (indexBytes > m->totalSize - m->indexOffset) { *why = "index does not fit in the file"; return MOUNT_INVALID; }
	m->runsOffset = m->indexOffset + VPAK_FANOUT_BYTES + (uint64_t)m->entryCount * VPAK_RECORD_BYTES;
	uint8_t *raw = malloc(VPAK_FANOUT_BYTES);
	uint32_t *fanout = malloc(VPAK_FANOUT_BYTES);
	MountResult result = MOUNT_OK;
	if (!raw || !fanout) {
		*why = "out of memory";
		result = MOUNT_TRANSIENT;
	} else if (readAt(m, m->indexOffset, raw, VPAK_FANOUT_BYTES) != 0) {
		*why = "fan-out table read failed";
		result = MOUNT_TRANSIENT;
	} else {
		for (unsigned i = 0; i <= VPAK_FANOUT_SLOTS && result == MOUNT_OK; i++) {
			fanout[i] = le32(raw + 4u * i);
			if (i == 0 ? fanout[0] != 0 : fanout[i] < fanout[i - 1]) { *why = "fan-out table is not monotonic"; result = MOUNT_INVALID; }
		}
		if (result == MOUNT_OK && fanout[VPAK_FANOUT_SLOTS] != m->entryCount) {
			*why = "fan-out total differs from the entry count";
			result = MOUNT_INVALID;
		}
	}
	free(raw);
	if (result == MOUNT_OK) m->fanout = fanout;
	else free(fanout);
	return result;
}

/* Opens and validates `<prefix>msr.vpak` into a new mount (never NULL except when out of memory). Anything wrong with
 * the archive's contents makes it count as damaged (remembered); a read error or lack of memory is retried on the next
 * lookup. `note` receives the log line. Lock held. */
static Mount *openMount(const char *prefix, size_t prefixLength, unsigned attempts, char *note)
{
	Mount *m = calloc(1, sizeof *m);
	if (!m) return NULL;
	m->fd = -1;
	m->prefixLength = prefixLength;
	memcpy(m->prefix, prefix, prefixLength);
	char path[sizeof m->prefix + sizeof VFS_ARCHIVE_NAME];
	memcpy(path, prefix, prefixLength);
	memcpy(path + prefixLength, VFS_ARCHIVE_NAME, sizeof VFS_ARCHIVE_NAME);
#ifdef MSR_ROMFS
	char image[MSR_IMAGE_PATH_BYTES];
	int fd = open(imageReadPath(path, image), O_RDONLY);
#else
	int fd = open(path, O_RDONLY);
#endif
	if (fd < 0) {
		int err = errno;
		if (err == ENOENT || err == ENOTDIR) {
			m->state = VFS_ABSENT;
			snprintf(note, VFS_NOTE, "VFS no archive at %s (loose files only)", path);
		} else {
			m->state = VFS_UNKNOWN;   /* e.g. out of file handles: try again on the next lookup */
			m->attempts = attempts + 1;
			if (m->attempts == 1) snprintf(note, VFS_NOTE, "VFS cannot open %s: %s (will retry)", path, strerror(err));
		}
		return m;
	}
	g_stats.archiveOpens++;
	m->fd = fd;
	const char *why = "";
	MountResult result = validateMount(m, &why);
	int err = errno;
	if (result == MOUNT_OK) {
		m->state = VFS_READY;
		m->recent = calloc(1, sizeof *m->recent);   /* optional, all misses take the ordinary path */
		snprintf(note, VFS_NOTE, "VFS mounted %s: %u entries, %llu bytes VPAK%u", path, (unsigned)m->entryCount,
		         (unsigned long long)m->totalSize, m->grouped ? VPAK_GROUPED_VERSION : VPAK_VERSION);
		return m;
	}
	close(fd);
	m->fd = -1;
	if (result == MOUNT_INVALID) {
		g_stats.badArchives++;
		m->state = VFS_BAD;
		snprintf(note, VFS_NOTE, "VFS REJECTED %s: %s; circuits/ and vehicles/ come from loose files only", path, why);
	} else {
		g_stats.transientFailures++;
		m->state = VFS_UNKNOWN;
		m->attempts = attempts + 1;
		if (m->attempts == 1)
			snprintf(note, VFS_NOTE, "VFS cannot read %s: %s (%s); will retry", path, why, strerror(err));
	}
	return m;
}

/* The fan-out table is immutable on a mount, so the first record
 * identifies a nonempty bucket. Zero means vacant. Lock held. */
static const uint8_t *readGroup(Mount *m, uint32_t first, uint32_t count, uint64_t base)
{
	RecentGroups *groups = &m->recent->groups;
	for (unsigned i = 0; i < HOT_GROUPS; i++) {
		if (groups->key[i] == first + 1u) {
			g_stats.indexHits++;
			return groups->data[i];
		}
	}
	unsigned i = groups->next;
	groups->key[i] = 0;   /* a failed read may have overwritten the old bytes */
	g_stats.indexReads++;
	g_stats.indexBytes += (size_t)count * VPAK_RECORD_BYTES;
	if (readAt(m, base, groups->data[i], (size_t)count * VPAK_RECORD_BYTES) != 0) return NULL;
	groups->key[i] = first + 1u;
	groups->next = (i + 1u) % HOT_GROUPS;
	return groups->data[i];
}

/* Finds the record for `key`. Returns 1 found, 0 absent, -1 on a read error or an inconsistent record. Lock held. */
static int mountLookup(Mount *m, const char *key, Entry *entry)
{
	g_stats.lookups++;
	unsigned bucket = 0;
	uint64_t hash = pathHash(key, m->grouped, &bucket);
	uint32_t first = m->fanout[bucket], count = m->fanout[bucket + 1] - first;
	if (!count) return 0;
	uint64_t base = m->indexOffset + VPAK_FANOUT_BYTES + (uint64_t)first * VPAK_RECORD_BYTES;
	/* A zero hash is valid. Always look it up on disk (empty slots are zero). */
	uint8_t *slot = m->recent && !m->grouped && hash ? m->recent->records[hash & (HOT_ENTRIES - 1u)] : NULL;
	int found = slot && le64(slot) == hash;
	const uint8_t *bulk = NULL;
	uint8_t *temporary = NULL;
	if (m->grouped && m->recent && count <= GROUP_ENTRIES) {
		bulk = readGroup(m, first, count, base);
		if (!bulk) return -1;
	} else if (!found && count <= VPAK_BULK_RECORDS) {
		g_stats.indexReads++;
		g_stats.indexBytes += (size_t)count * VPAK_RECORD_BYTES;
		temporary = malloc((size_t)count * VPAK_RECORD_BYTES);
		if (!temporary || readAt(m, base, temporary, (size_t)count * VPAK_RECORD_BYTES) != 0) {
			int err = temporary ? errno : ENOMEM;
			free(temporary);
			errno = err;
			return -1;
		}
		bulk = temporary;
	}
	uint8_t single[VPAK_RECORD_BYTES];
	const uint8_t *record = found ? slot : NULL;
	if (found) g_stats.indexHits++;
	uint32_t low = 0, high = count;
	while (!found && low < high) {
		uint32_t mid = low + (high - low) / 2;
		if (bulk) record = bulk + (size_t)mid * VPAK_RECORD_BYTES;
		else {
			g_stats.indexReads++;
			g_stats.indexBytes += sizeof single;
			if (readAt(m, base + (uint64_t)mid * VPAK_RECORD_BYTES, single, sizeof single) != 0) return -1;
			record = single;
		}
		uint64_t candidate = le64(record);
		if (candidate == hash) { found = 1; break; }
		if (candidate < hash) low = mid + 1;
		else high = mid;
	}
	int result = 0;
	if (found) {
		entry->size = le32(record + 8);
		entry->crc = le32(record + 12);
		entry->a = le32(record + 16);
		entry->b = le32(record + 20);
		entry->isDirectory = entry->size == VPAK_DIR_SIZE;
		result = 1;
		if (entry->isDirectory) {
			entry->size = 0;
		} else if (entry->size) {
			/* where the bytes live must be inside the archive; the run table is checked when the file is opened */
			int sane;
			if (entry->b == 1)
				sane = entry->a >= VPAK_HEADER_BYTES && entry->a <= m->dataEnd && entry->size <= m->dataEnd - entry->a;
			else
				sane = entry->b >= 2 && entry->b <= VPAK_MAX_RUNS_PER_FILE && entry->a <= m->runCount &&
				       entry->b <= m->runCount - entry->a;
			if (!sane) { result = -1; errno = EIO; }
		}
	}
	if (result > 0 && slot && record != slot) memcpy(slot, record, VPAK_RECORD_BYTES);
	free(temporary);
	if (result > 0) g_stats.hits++;
	return result;
}

/* Splits `path` into the pack prefix and the archive key ("circuits/..." or "vehicles/..."). Returns 0 for paths outside
 * the archived trees. */
static size_t treeNameLength(const char *p)
{
	for (size_t i = 0; i < TREE_COUNT; i++) {
		size_t n = strlen(kTrees[i]);
		if (!strncmp(p, kTrees[i], n) && (p[n] == '/' || p[n] == '\0')) return n;
	}
	return 0;
}

static int splitPath(const char *path, size_t *prefixLength, char *key)
{
	const char *tail = NULL;
	if (g_rootForced) {
		size_t length = strlen(g_root);
		if (strncmp(path, g_root, length)) return 0;
		tail = path + length;
		*prefixLength = length;
	} else {
		/* the first path component that names an archived tree; what precedes it is the pack root */
		for (const char *p = path; *p; p++)
			if ((p == path || p[-1] == '/') && treeNameLength(p)) {
				tail = p;
				*prefixLength = (size_t)(p - path);
				break;
			}
	}
	if (!tail || !treeNameLength(tail)) return 0;
	if (*prefixLength >= VFS_PREFIX_MAX) return 0;
	/* Normalise: collapse "//", drop "." segments and a trailing slash, refuse "..". */
	size_t n = 0;
	for (const char *p = tail; *p;) {
		while (*p == '/') p++;
		const char *segment = p;
		while (*p && *p != '/') p++;
		size_t length = (size_t)(p - segment);
		if (!length || (length == 1 && segment[0] == '.')) continue;
		if (length == 2 && segment[0] == '.' && segment[1] == '.') return 0;
		if (n + length + 1 >= VFS_KEY_MAX) return 0;
		if (n) key[n++] = '/';
		memcpy(key + n, segment, length);
		n += length;
	}
	key[n] = '\0';
	return n > 0;
}

/* Returns 1 with `entry` filled (and entry->mount referenced) when the archive holds the path; 0 to use the plain libc
 * call. */
static int resolve(const char *path, Entry *entry)
{
	char key[VFS_KEY_MAX];
	size_t prefixLength;
	if (!path || !splitPath(path, &prefixLength, key)) return 0;
	char note[VFS_NOTE] = "", change[VFS_NOTE] = "", lookupNote[VFS_NOTE] = "";
	int result = 0;
	VFS_LOCK();
	Mount *m = g_current;
	if (!m || m->prefixLength != prefixLength || memcmp(m->prefix, path, prefixLength) || m->state == VFS_UNKNOWN) {
		unsigned attempts = 0;
		if (m && m->state == VFS_UNKNOWN && m->prefixLength == prefixLength && !memcmp(m->prefix, path, prefixLength))
			attempts = m->attempts;
		else if (m && m->state == VFS_READY)
			snprintf(change, sizeof change, "VFS pack root changed from %s to %.*s; files already open keep reading the old archive",
			         m->prefix, (int)prefixLength, path);
		dropCurrent(0);
		g_current = m = openMount(path, prefixLength, attempts, note);
	}
	if (m && m->state == VFS_READY) {
		int found = mountLookup(m, key, entry);
		if (found > 0) {
			m->refs++;
			entry->mount = m;
			result = 1;
		} else if (found < 0) {
			g_stats.lookupErrors++;
			if (!m->lookupErrorLogged) {
				m->lookupErrorLogged = 1;
				snprintf(lookupNote, sizeof lookupNote, "VFS index read failed for %s (%s)", key, strerror(errno));
			}
		}
	}
	VFS_UNLOCK();
	vfsLog(change);
	vfsLog(note);
	vfsLog(lookupNote);
	return result;
}

/* ------------------------------------------------------------------------------------------------ served files */

static uint32_t runEnd(const Served *s, uint32_t index)
{
	return index + 1 < s->runCount ? s->runs[index + 1].fileOffset : s->size;
}

/* One archive request of at most VFS_SLICE bytes. Takes the lock itself. */
static int readPiece(const Served *s, uint64_t offset, uint8_t *buffer, uint32_t length)
{
	int result, err = 0;
	VFS_LOCK();
	const Mount *m = s->mount;
	if (m->state != VFS_READY || m->fd < 0) {
		err = EIO;
		result = -1;
	} else {
		result = readAt(m, offset, buffer, length);
		if (result == 0) {
			g_stats.dataReads++;
			g_stats.dataBytes += length;
			if (length > g_stats.maxRead) g_stats.maxRead = length;
		} else {
			err = errno;
		}
	}
	VFS_UNLOCK();
	if (result) errno = err;
	return result;
}

/* Reads `length` bytes at file position `position` into `buffer`: one archive request per run touched, cut into slices
 * of VFS_SLICE so other threads get the archive in between. */
static int copyRange(Served *s, uint32_t position, uint8_t *buffer, uint32_t length)
{
	while (length) {
		uint32_t i = s->cursor;
		if (position < s->runs[i].fileOffset || position >= runEnd(s, i)) {
			uint32_t low = 0, high = s->runCount;   /* last run whose fileOffset <= position */
			while (high - low > 1) {
				uint32_t mid = low + (high - low) / 2;
				if (s->runs[mid].fileOffset <= position) low = mid;
				else high = mid;
			}
			i = s->cursor = low;
		}
		uint32_t take = runEnd(s, i) - position;
		if (take > length) take = length;
		if (take > VFS_SLICE) take = VFS_SLICE;
		if (readPiece(s, (uint64_t)s->runs[i].dataOffset + (position - s->runs[i].fileOffset), buffer, take) != 0) return -1;
		position += take;
		buffer += take;
		length -= take;
		if (length) VFS_YIELD();
	}
	return 0;
}

static int servedRead(void *cookie, char *buffer, VfsLength length)
{
	Served *s = cookie;
	int64_t left = (int64_t)s->size - s->position;
	if (left <= 0 || length <= 0) return 0;
	size_t want = (size_t)length < (size_t)left ? (size_t)length : (size_t)left;
	if (want > (size_t)INT_MAX) want = (size_t)INT_MAX;   /* the cookie returns an int */
	/* A loader often reads a small header followed by one large payload.
	 * Reuse the prefix already fetched for the header, even when stdio
	 * requests the rest straight into the caller's buffer. */
	const uint32_t position = (uint32_t)s->position;
	uint32_t cached = 0;
	if (s->cache && position >= s->cacheStart && position < s->cacheStart + s->cacheLength) {
		VFS_LOCK();
		int ready = s->mount->state == VFS_READY && s->mount->fd >= 0;
		VFS_UNLOCK();
		if (!ready) { errno = EIO; return -1; }
		cached = s->cacheStart + s->cacheLength - position;
	} else if (want < VFS_DIRECT_MIN) {
		if (!s->cache) {
			/* The vehicle CRC pass and model loaders stream small files
			 * from the start. Keep the smaller window for a first seek,
			 * large files, and memory pressure on either console. */
			uint32_t cap = s->size < VFS_READAHEAD ? s->size : VFS_READAHEAD;
			if (position == 0 && s->size <= VFS_SMALL_FILE) cap = s->size;
			s->cache = malloc(cap);
			if (!s->cache && cap > VFS_READAHEAD) {
				cap = VFS_READAHEAD;
				s->cache = malloc(cap);
			}
			if (!s->cache) { errno = ENOMEM; return -1; }
			s->cacheCapacity = cap;
		}
		uint32_t window = s->size - position;
		if (window > s->cacheCapacity) window = s->cacheCapacity;
		s->cacheLength = 0;
		if (copyRange(s, position, s->cache, window) != 0) return -1;
		s->cacheStart = position;
		s->cacheLength = cached = window;
	}
	/* Small reads may stop at a window boundary. Large reads keep the same
	 * return size and slicing as before. Advance only after a complete read. */
	if (want < VFS_DIRECT_MIN && want > cached) want = cached;
	if (cached > want) cached = (uint32_t)want;
	if (cached) memcpy(buffer, s->cache + (position - s->cacheStart), cached);
	if (want > cached && copyRange(s, position + cached, (uint8_t *)buffer + cached,
	                               (uint32_t)want - cached) != 0) return -1;
	s->position += (int64_t)want;
	return (int)want;
}

static VfsPos servedSeek(void *cookie, VfsPos offset, int whence)
{
	Served *s = cookie;
	int64_t target;
	switch (whence) {
	case SEEK_SET: target = (int64_t)offset; break;
	case SEEK_CUR: target = s->position + (int64_t)offset; break;
	case SEEK_END: target = (int64_t)s->size + (int64_t)offset; break;
	default: errno = EINVAL; return (VfsPos)-1;
	}
	if (target < 0) { errno = EINVAL; return (VfsPos)-1; }
	s->position = target;
	return (VfsPos)target;
}

static int servedClose(void *cookie)
{
	Served *s = cookie;
	VFS_LOCK();
	for (Served **p = &g_served; *p; p = &(*p)->next)
		if (*p == s) { *p = s->next; break; }
	mountRelease(s->mount);
	VFS_UNLOCK();
	if (s->runs != &s->single) free(s->runs);
	free(s->cache);
	free(s);
	return 0;
}

static void releaseMount(Mount *m)
{
	VFS_LOCK();
	mountRelease(m);
	VFS_UNLOCK();
}

/* Builds the run list of a newly opened file. Lock held. Returns 0 on success. */
static int loadRuns(Served *s, const Entry *entry)
{
	const Mount *m = s->mount;
	if (entry->b == 1) {
		s->single = (Run){ 0, entry->a };
		s->runs = &s->single;
		s->runCount = 1;
		return 0;
	}
	size_t bytes = (size_t)entry->b * VPAK_RUN_BYTES;
	uint8_t *raw = malloc(bytes);
	Run *runs = malloc((size_t)entry->b * sizeof *runs);
	RecentList *list = m->recent && entry->b <= HOT_RUNS ? &m->recent->lists[entry->a % HOT_LISTS] : NULL;
	int hit = list && list->first == entry->a && list->count == entry->b;
	int ok = raw && runs;
	if (ok && hit) {
		memcpy(raw, list->data, bytes);
		g_stats.runTableHits++;
	} else if (ok) {
		ok = readAt(m, m->runsOffset + (uint64_t)entry->a * VPAK_RUN_BYTES, raw, bytes) == 0;
		if (ok) g_stats.runTableReads++;
	}
	for (uint32_t i = 0; ok && i < entry->b; i++) {
		runs[i].fileOffset = le32(raw + (size_t)i * VPAK_RUN_BYTES);
		runs[i].dataOffset = le32(raw + (size_t)i * VPAK_RUN_BYTES + 4);
		/* offsets strictly increase from 0 and stay inside the file */
		ok = (i == 0 ? runs[0].fileOffset == 0 : runs[i].fileOffset > runs[i - 1].fileOffset) &&
		     runs[i].fileOffset < entry->size;
	}
	for (uint32_t i = 0; ok && i < entry->b; i++) {
		/* every run lies inside the data area */
		uint32_t end = i + 1 < entry->b ? runs[i + 1].fileOffset : entry->size;
		ok = runs[i].dataOffset >= VPAK_HEADER_BYTES && runs[i].dataOffset <= m->dataEnd &&
		     end - runs[i].fileOffset <= m->dataEnd - runs[i].dataOffset;
	}
	if (ok && list && !hit) {
		list->first = entry->a;
		list->count = entry->b;
		memcpy(list->data, raw, bytes);
	}
	free(raw);
	if (!ok) {
		free(runs);
		errno = EIO;
		return -1;
	}
	s->runs = runs;
	s->runCount = entry->b;
	return 0;
}

FILE *vfs_fopen(const char *path, const char *mode)
{
	Entry entry;
	if (path && mode && mode[0] == 'r' && !strchr(mode, '+') && resolve(path, &entry)) {
		if (entry.isDirectory) { releaseMount(entry.mount); errno = EISDIR; return NULL; }
		Served *s = calloc(1, sizeof *s);
		if (!s) { releaseMount(entry.mount); errno = ENOMEM; return NULL; }
		s->size = entry.size;
		s->mount = entry.mount;        /* the reference moves to the served file */
		if (entry.size) {
			VFS_LOCK();
			int bad = s->mount->state != VFS_READY || loadRuns(s, &entry) != 0;
			VFS_UNLOCK();
			if (bad) {
				errno = EIO;
				releaseMount(s->mount);
				free(s);
				return NULL;
			}
		} else {
			s->runs = &s->single;   /* an empty file never reaches copyRange */
			s->runCount = 1;
		}
		FILE *file = funopen(s, servedRead, NULL, servedSeek, servedClose);
		if (!file) {
			int err = errno;
			if (s->runs != &s->single) free(s->runs);
			releaseMount(s->mount);
			free(s);
			errno = err;
			return NULL;
		}
		VFS_LOCK();
		s->file = file;
		s->id = g_nextId++;
		s->next = g_served;
		g_served = s;
		g_stats.served++;
		VFS_UNLOCK();
		return file;
	}
#ifdef MSR_ROMFS
	char image[MSR_IMAGE_PATH_BYTES];
	if (mode && mode[0] == 'r' && !strchr(mode, '+')) path = imageReadPath(path, image);
#endif
	return fopen(path, mode);
}

int vfs_stat(const char *path, struct stat *st)
{
	Entry entry;
	if (st && resolve(path, &entry)) {
		memset(st, 0, sizeof *st);
		st->st_mode = entry.isDirectory ? (S_IFDIR | 0555) : (S_IFREG | 0444);
		st->st_size = (off_t)entry.size;
		st->st_nlink = 1;
		releaseMount(entry.mount);
		return 0;
	}
#ifdef MSR_ROMFS
	char image[MSR_IMAGE_PATH_BYTES];
	path = imageReadPath(path, image);
#endif
	return stat(path, st);
}

int vfs_fileno(FILE *file)
{
	int fd = -1;
	VFS_LOCK();
	for (const Served *s = g_served; s; s = s->next)
		if (s->file == file) { fd = VFS_FD_BASE - s->id; break; }
	VFS_UNLOCK();
	return fd != -1 ? fd : fileno(file);
}

int vfs_fstat(int fd, struct stat *st)
{
	if (fd >= VFS_FD_BASE) return fstat(fd, st);
	int found = 0;
	VFS_LOCK();
	for (const Served *s = g_served; s && !found; s = s->next)
		if (VFS_FD_BASE - s->id == fd) {
			memset(st, 0, sizeof *st);
			st->st_mode = S_IFREG | 0444;
			st->st_size = (off_t)s->size;
			st->st_nlink = 1;
			found = 1;
		}
	VFS_UNLOCK();
	if (!found) errno = EBADF;
	return found ? 0 : -1;
}

unsigned vfs_file_runs(FILE *file)
{
	unsigned runs = 0;
	VFS_LOCK();
	for (const Served *s = g_served; s; s = s->next)
		if (s->file == file) { runs = s->size ? s->runCount : 0; break; }
	VFS_UNLOCK();
	return runs;
}

void vfs_set_root(const char *root)
{
	VFS_LOCK();
	if (root && strlen(root) < sizeof g_root) {
		strcpy(g_root, root);
		g_rootForced = 1;
	} else {
		g_root[0] = '\0';
		g_rootForced = 0;
	}
	dropCurrent(1);
	VFS_UNLOCK();
}

void vfs_reset(void)
{
	VFS_LOCK();
	dropCurrent(1);
	VFS_UNLOCK();
}

void vfs_get_stats(VfsStats *out)
{
	VFS_LOCK();
	*out = g_stats;
	if (g_current && g_current->state == VFS_READY)
		out->archiveVersion = g_current->grouped ? VPAK_GROUPED_VERSION : VPAK_VERSION;
	VFS_UNLOCK();
}

VfsMountState vfs_mount_state(void)
{
	VFS_LOCK();
	VfsMountState state = g_current ? g_current->state : VFS_UNKNOWN;
	VFS_UNLOCK();
	return state;
}
