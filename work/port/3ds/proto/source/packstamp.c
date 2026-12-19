/* PACK.txt grammar (ASCII, LF):
 *   MSRPACK <format>
 *   schema=<n>
 *   parts=core,frontend,audio
 *   pack_id=<16 hex>
 *   data_rev=<n>            root stamp only, optional (pack_rev.h)
 *   built_from=<8 hex>      root stamp only, optional
 *   file=<crc32 hex8> <size dec> <relative/path>
 *   end=<file count>
 */
#include "packstamp.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#ifdef __3DS__
#include <3ds.h>
#include <3ds/util/utf.h>
#endif

static void copyBounded(char *dst, size_t n, const char *src)
{
	size_t k = strlen(src);
	if (k >= n) k = n - 1;
	memcpy(dst, src, k);
	dst[k] = '\0';
}

uint32_t packCrc32(uint32_t crc, const void *data, size_t len)
{
	/* Each entry is eight reflected steps of polynomial 0xEDB88320. */
	static const uint32_t byteTable[256] = {
		0x00000000u, 0x77073096u, 0xee0e612cu, 0x990951bau, 0x076dc419u, 0x706af48fu, 0xe963a535u, 0x9e6495a3u,
		0x0edb8832u, 0x79dcb8a4u, 0xe0d5e91eu, 0x97d2d988u, 0x09b64c2bu, 0x7eb17cbdu, 0xe7b82d07u, 0x90bf1d91u,
		0x1db71064u, 0x6ab020f2u, 0xf3b97148u, 0x84be41deu, 0x1adad47du, 0x6ddde4ebu, 0xf4d4b551u, 0x83d385c7u,
		0x136c9856u, 0x646ba8c0u, 0xfd62f97au, 0x8a65c9ecu, 0x14015c4fu, 0x63066cd9u, 0xfa0f3d63u, 0x8d080df5u,
		0x3b6e20c8u, 0x4c69105eu, 0xd56041e4u, 0xa2677172u, 0x3c03e4d1u, 0x4b04d447u, 0xd20d85fdu, 0xa50ab56bu,
		0x35b5a8fau, 0x42b2986cu, 0xdbbbc9d6u, 0xacbcf940u, 0x32d86ce3u, 0x45df5c75u, 0xdcd60dcfu, 0xabd13d59u,
		0x26d930acu, 0x51de003au, 0xc8d75180u, 0xbfd06116u, 0x21b4f4b5u, 0x56b3c423u, 0xcfba9599u, 0xb8bda50fu,
		0x2802b89eu, 0x5f058808u, 0xc60cd9b2u, 0xb10be924u, 0x2f6f7c87u, 0x58684c11u, 0xc1611dabu, 0xb6662d3du,
		0x76dc4190u, 0x01db7106u, 0x98d220bcu, 0xefd5102au, 0x71b18589u, 0x06b6b51fu, 0x9fbfe4a5u, 0xe8b8d433u,
		0x7807c9a2u, 0x0f00f934u, 0x9609a88eu, 0xe10e9818u, 0x7f6a0dbbu, 0x086d3d2du, 0x91646c97u, 0xe6635c01u,
		0x6b6b51f4u, 0x1c6c6162u, 0x856530d8u, 0xf262004eu, 0x6c0695edu, 0x1b01a57bu, 0x8208f4c1u, 0xf50fc457u,
		0x65b0d9c6u, 0x12b7e950u, 0x8bbeb8eau, 0xfcb9887cu, 0x62dd1ddfu, 0x15da2d49u, 0x8cd37cf3u, 0xfbd44c65u,
		0x4db26158u, 0x3ab551ceu, 0xa3bc0074u, 0xd4bb30e2u, 0x4adfa541u, 0x3dd895d7u, 0xa4d1c46du, 0xd3d6f4fbu,
		0x4369e96au, 0x346ed9fcu, 0xad678846u, 0xda60b8d0u, 0x44042d73u, 0x33031de5u, 0xaa0a4c5fu, 0xdd0d7cc9u,
		0x5005713cu, 0x270241aau, 0xbe0b1010u, 0xc90c2086u, 0x5768b525u, 0x206f85b3u, 0xb966d409u, 0xce61e49fu,
		0x5edef90eu, 0x29d9c998u, 0xb0d09822u, 0xc7d7a8b4u, 0x59b33d17u, 0x2eb40d81u, 0xb7bd5c3bu, 0xc0ba6cadu,
		0xedb88320u, 0x9abfb3b6u, 0x03b6e20cu, 0x74b1d29au, 0xead54739u, 0x9dd277afu, 0x04db2615u, 0x73dc1683u,
		0xe3630b12u, 0x94643b84u, 0x0d6d6a3eu, 0x7a6a5aa8u, 0xe40ecf0bu, 0x9309ff9du, 0x0a00ae27u, 0x7d079eb1u,
		0xf00f9344u, 0x8708a3d2u, 0x1e01f268u, 0x6906c2feu, 0xf762575du, 0x806567cbu, 0x196c3671u, 0x6e6b06e7u,
		0xfed41b76u, 0x89d32be0u, 0x10da7a5au, 0x67dd4accu, 0xf9b9df6fu, 0x8ebeeff9u, 0x17b7be43u, 0x60b08ed5u,
		0xd6d6a3e8u, 0xa1d1937eu, 0x38d8c2c4u, 0x4fdff252u, 0xd1bb67f1u, 0xa6bc5767u, 0x3fb506ddu, 0x48b2364bu,
		0xd80d2bdau, 0xaf0a1b4cu, 0x36034af6u, 0x41047a60u, 0xdf60efc3u, 0xa867df55u, 0x316e8eefu, 0x4669be79u,
		0xcb61b38cu, 0xbc66831au, 0x256fd2a0u, 0x5268e236u, 0xcc0c7795u, 0xbb0b4703u, 0x220216b9u, 0x5505262fu,
		0xc5ba3bbeu, 0xb2bd0b28u, 0x2bb45a92u, 0x5cb36a04u, 0xc2d7ffa7u, 0xb5d0cf31u, 0x2cd99e8bu, 0x5bdeae1du,
		0x9b64c2b0u, 0xec63f226u, 0x756aa39cu, 0x026d930au, 0x9c0906a9u, 0xeb0e363fu, 0x72076785u, 0x05005713u,
		0x95bf4a82u, 0xe2b87a14u, 0x7bb12baeu, 0x0cb61b38u, 0x92d28e9bu, 0xe5d5be0du, 0x7cdcefb7u, 0x0bdbdf21u,
		0x86d3d2d4u, 0xf1d4e242u, 0x68ddb3f8u, 0x1fda836eu, 0x81be16cdu, 0xf6b9265bu, 0x6fb077e1u, 0x18b74777u,
		0x88085ae6u, 0xff0f6a70u, 0x66063bcau, 0x11010b5cu, 0x8f659effu, 0xf862ae69u, 0x616bffd3u, 0x166ccf45u,
		0xa00ae278u, 0xd70dd2eeu, 0x4e048354u, 0x3903b3c2u, 0xa7672661u, 0xd06016f7u, 0x4969474du, 0x3e6e77dbu,
		0xaed16a4au, 0xd9d65adcu, 0x40df0b66u, 0x37d83bf0u, 0xa9bcae53u, 0xdebb9ec5u, 0x47b2cf7fu, 0x30b5ffe9u,
		0xbdbdf21cu, 0xcabac28au, 0x53b39330u, 0x24b4a3a6u, 0xbad03605u, 0xcdd70693u, 0x54de5729u, 0x23d967bfu,
		0xb3667a2eu, 0xc4614ab8u, 0x5d681b02u, 0x2a6f2b94u, 0xb40bbe37u, 0xc30c8ea1u, 0x5a05df1bu, 0x2d02ef8du,
	};
	const unsigned char *p = data;
	crc = ~crc;
	while (len--) crc = (crc >> 8) ^ byteTable[(crc ^ *p++) & 255u];
	return ~crc;
}

static int safePath(const char *p)
{
	return p[0] && p[0] != '/' && !strstr(p, "..") && !strchr(p, ':') && !strchr(p, '\\') && strlen(p) < 160;
}

static PackResult fail(PackStatus *st, PackResult r, const char *d)
{
	st->result = r;
	copyBounded(st->detail, sizeof st->detail, d ? d : "");
	return r;
}

typedef struct {
	LoadContinue keepGoing;
	void *context;
	bool cancelled;
} PackProgress;

static bool packContinue(PackProgress *progress)
{
	if (!progress->cancelled)
		progress->cancelled = !loadContinue(progress->keepGoing, progress->context);
	return !progress->cancelled;
}

static PackResult checkContent(FILE *f, uint32_t expectedCrc, unsigned long remaining, PackProgress *progress)
{
	if (fseek(f, 0, SEEK_SET) != 0) return PACK_ERR_IO;
	unsigned char buf[4096];
	uint32_t crc = 0;
	while (remaining) {
		if (!packContinue(progress)) return PACK_ERR_CANCELLED;
		size_t chunk = remaining < sizeof buf ? (size_t)remaining : sizeof buf;
		if (fread(buf, 1, chunk, f) != chunk) return ferror(f) ? PACK_ERR_IO : PACK_ERR_SIZE;
		crc = packCrc32(crc, buf, chunk);
		remaining -= chunk;
	}
	if (!packContinue(progress)) return PACK_ERR_CANCELLED;
	int extra = fgetc(f);
	if (ferror(f)) return PACK_ERR_IO;
	if (extra != EOF) return PACK_ERR_SIZE;
	return crc == expectedCrc ? PACK_OK : PACK_ERR_CRC;
}

static PackResult checkFile(const char *root, const char *rel, uint32_t crc, unsigned long size, int verify,
                            PackStatus *st, PackProgress *progress)
{
	if (!packContinue(progress)) return fail(st, PACK_ERR_CANCELLED, rel);
	char path[320];
	snprintf(path, sizeof path, "%s%s", root, rel);
	FILE *f = fopen(path, "rb");
	if (!f) return fail(st, errno == ENOENT ? PACK_ERR_MISSING_FILE : PACK_ERR_IO, rel);

	long length = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
	PackResult r = PACK_OK;
	if (length < 0) r = PACK_ERR_IO;
	else if ((unsigned long)length != size) r = PACK_ERR_SIZE;
	else if (verify) r = checkContent(f, crc, size, progress);
	if (fclose(f) != 0 && r == PACK_OK) r = PACK_ERR_IO;
	return r == PACK_OK ? r : fail(st, r, rel);
}

#ifdef __3DS__
#define PACK_DIRECTORY_BATCH_ENTRIES 32
#define PACK_STAMP_BUFFER_BYTES (16 * 1024)
typedef struct { char name[160]; u64 size; } PackDirectoryFile;
typedef struct {
	FS_Archive archive;
	FS_DirectoryEntry *batch;
	char directory[160];
	unsigned count, reads;
	PackDirectoryFile files[1024];
	PackDirectoryFile rootFiles[PACK_DIRECTORY_BATCH_ENTRIES];
	unsigned rootCount;
	bool rootReady;
} PackDirectory;

static int compareDirectoryFiles(const void *a, const void *b)
{
	const PackDirectoryFile *left = a, *right = b;
	return strcmp(left->name, right->name);
}

static int compareDirectoryName(const void *key, const void *entry)
{
	const PackDirectoryFile *file = entry;
	return strcmp(key, file->name);
}

static bool scanDirectory(PackDirectory *index, const char *path, FS_DirectoryEntry *entries, u32 batchSize,
                          PackProgress *progress)
{
	index->count = 0;
	if (!packContinue(progress)) return false;
	Handle handle;
	if (R_FAILED(FSUSER_OpenDirectory(&handle, index->archive, fsMakePath(PATH_ASCII, path)))) return false;
	bool ok = true;
	unsigned capacity = sizeof index->files / sizeof index->files[0];
	while (index->count < capacity) {
		if (!packContinue(progress)) {
			ok = false;
			break;
		}
		u32 read = 0;
		index->reads++;
		if (R_FAILED(FSDIR_Read(handle, &read, batchSize, entries)) || read > batchSize) {
			ok = false;
			break;
		}
		if (!read) break;
		for (u32 i = 0; i < read && index->count < capacity; i++) {
			if (entries[i].attributes & FS_ATTRIBUTE_DIRECTORY) continue;
			char *filename = index->files[index->count].name;
			ssize_t n = utf16_to_utf8((uint8_t *)filename, entries[i].name, sizeof index->files[0].name - 1);
			if (n <= 0 || (size_t)n >= sizeof index->files[0].name - 1) continue;
			filename[n] = '\0';
			index->files[index->count++].size = entries[i].fileSize;
		}
	}
	if (R_FAILED(FSDIR_Close(handle))) ok = false;
	if (ok) qsort(index->files, index->count, sizeof index->files[0], compareDirectoryFiles);
	else index->count = 0;
	return ok;
}

static bool directorySizeMatches(const PackDirectoryFile *files, unsigned count, const char *name, unsigned long size)
{
	const PackDirectoryFile *file = bsearch(name, files, count, sizeof files[0], compareDirectoryName);
	return file && file->size == size;
}

/* Reuse the current directory and a small root listing for this pack check.
 * A miss always goes through the ordinary file check. */
static bool indexedSize(PackDirectory *index, const char *root, const char *rel, unsigned long size,
                        PackProgress *progress)
{
	const char *slash = strrchr(rel, '/');
	const char *name = slash ? slash + 1 : rel;
	size_t prefix = (size_t)(name - rel);
	if (!prefix && index->rootReady)
		return directorySizeMatches(index->rootFiles, index->rootCount, name, size);
	if (strlen(index->directory) != prefix || strncmp(index->directory, rel, prefix)) {
		memcpy(index->directory, rel, prefix);
		index->directory[prefix] = '\0';
		index->count = 0;
		char path[320];
		int length = snprintf(path, sizeof path, "%s%s", root + 5, index->directory);
		if (length <= 0 || (size_t)length >= sizeof path) return false;
		if (path[length - 1] == '/' && length > 1) path[length - 1] = '\0';
		if (!index->batch || !scanDirectory(index, path, index->batch, PACK_DIRECTORY_BATCH_ENTRIES, progress)) {
			if (progress->cancelled) return false;
			/* Retry from the start with the previous size, and use it for later directories. */
			free(index->batch);
			index->batch = NULL;
			FS_DirectoryEntry entries[8];
			if (!scanDirectory(index, path, entries, sizeof entries / sizeof entries[0], progress)) return false;
		}
		/* Lexicographic stamps revisit the root between child directories. */
		if (!prefix && index->count <= PACK_DIRECTORY_BATCH_ENTRIES) {
			memcpy(index->rootFiles, index->files, index->count * sizeof index->files[0]);
			index->rootCount = index->count;
			index->rootReady = true;
		}
	}
	return directorySizeMatches(index->files, index->count, name, size);
}
#endif

PackResult packCheck(const char *root, unsigned required, int verify, PackStatus *st)
{
	return packCheckWithProgress(root, required, verify, st, NULL, NULL);
}

static int vehiclePackFile(const char *path)
{
	return !strcmp(path, "manifest.txt") || !strcmp(path, "vehicle_export.txt") ||
	       !strcmp(path, "selected_body.bin") ||
	       !strcmp(path, "selected_carparams.bin") || !strcmp(path, "carpose_parts.txt") ||
	       !strcmp(path, "car_parts.txt") || !strcmp(path, "car_materials.txt") ||
	       !strncmp(path, "models/vehicle_", sizeof "models/vehicle_" - 1) ||
	       !strncmp(path, "textures/car_", sizeof "textures/car_" - 1) ||
	       !strncmp(path, "textures/vehicle_", sizeof "textures/vehicle_" - 1);
}

PackResult packCheckWithProgress(const char *root, unsigned required, int verify, PackStatus *st,
                                LoadContinue keepGoing, void *context)
{
	memset(st, 0, sizeof *st);
	st->schema = -1;
	const int fullVerify = verify && verify != PACK_VERIFY_VEHICLE;
	PackProgress progress = { .keepGoing = keepGoing, .context = context };
	if (!packContinue(&progress)) return fail(st, PACK_ERR_CANCELLED, "PACK.txt");
	char path[320];
	snprintf(path, sizeof path, "%sPACK.txt", root);
	FILE *f = fopen(path, "rb");
	if (!f) return fail(st, errno == ENOENT ? PACK_ERR_NO_STAMP : PACK_ERR_IO, "PACK.txt");
#ifdef __3DS__
	char *stampBuffer = malloc(PACK_STAMP_BUFFER_BYTES);
	if (stampBuffer) setvbuf(f, stampBuffer, _IOFBF, PACK_STAMP_BUFFER_BYTES);
#endif
	char line[256];
	int fmt = 0, ended = 0;
	long endCount = -1;
	PackResult r = PACK_OK;
	if (!fgets(line, sizeof line, f) || sscanf(line, "MSRPACK %d", &fmt) != 1 || fmt != PACKSTAMP_FORMAT) {
		r = ferror(f) ? fail(st, PACK_ERR_IO, "PACK.txt") : fail(st, PACK_ERR_BAD_STAMP, "header");
	}
	if (r == PACK_OK && !packContinue(&progress)) r = fail(st, PACK_ERR_CANCELLED, "PACK.txt");
#ifdef __3DS__
	PackDirectory *index = NULL;
	/* The FAT directory scan cannot verify virtual files under an archive.
	 * Always check their listed sizes and requested CRCs via the mount. */
#ifdef MSR_ROMFS
	/* A directory listing of the writable SD cannot validate the image. */
	const bool archived = true;
#elif defined(MSR_VFS_H)
	const bool archived = vfs_file_runs(f) != 0;
#else
	const bool archived = false;
#endif
	if (r == PACK_OK && !fullVerify && !archived && !strncmp(root, "sdmc:/", 6)) {
		index = calloc(1, sizeof *index);
		if (index && R_FAILED(FSUSER_OpenArchive(&index->archive, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, "")))) {
			free(index);
			index = NULL;
		}
		if (index) {
			index->directory[0] = '\1'; /* Force the first directory read, even for root files. */
			index->batch = malloc(PACK_DIRECTORY_BATCH_ENTRIES * sizeof *index->batch);
		}
	}
#endif
	unsigned lines = 0;
	while (r == PACK_OK) {
		if ((lines++ & 31u) == 0 && !packContinue(&progress)) {
			r = fail(st, PACK_ERR_CANCELLED, "PACK.txt");
			break;
		}
		if (!fgets(line, sizeof line, f)) break;
		char *e = strpbrk(line, "\r\n");
		if (!e) { r = fail(st, PACK_ERR_BAD_STAMP, "line too long"); break; }
		*e = '\0';
		if (!line[0] || line[0] == '#') continue;
		if (ended) { r = fail(st, PACK_ERR_BAD_STAMP, "data after end"); break; }
		if (!strncmp(line, "schema=", 7)) {
			char *q; long v = strtol(line + 7, &q, 10);
			if (*q || q == line + 7) { r = fail(st, PACK_ERR_BAD_STAMP, "schema"); break; }
			st->schema = (int)v;
			if (v < PACKSTAMP_LOADER_MIN) r = fail(st, PACK_ERR_TOO_OLD, "schema");
			else if (v > PACKSTAMP_LOADER_MAX) r = fail(st, PACK_ERR_TOO_NEW, "schema");
		} else if (!strncmp(line, "parts=", 6)) {
			char tmp[128]; copyBounded(tmp, sizeof tmp, line + 6);
			for (char *t = strtok(tmp, ","); t; t = strtok(NULL, ",")) {
				if (!strcmp(t, "core")) st->parts |= PACK_PART_CORE;
				else if (!strcmp(t, "frontend")) st->parts |= PACK_PART_FRONTEND;
				else if (!strcmp(t, "audio")) st->parts |= PACK_PART_AUDIO;
			}
		} else if (!strncmp(line, "pack_id=", 8)) {
			copyBounded(st->packId, sizeof st->packId, line + 8);
		} else if (!strncmp(line, "file=", 5)) {
			if (st->schema < 0) { r = fail(st, PACK_ERR_BAD_STAMP, "file before schema"); break; }
			unsigned long crc, size; int off = 0;
			if (sscanf(line + 5, "%8lx %lu %n", &crc, &size, &off) != 2 || !off) { r = fail(st, PACK_ERR_BAD_STAMP, line); break; }
			const char *rel = line + 5 + off;
			if (!safePath(rel)) { r = fail(st, PACK_ERR_PATH, rel); break; }
			/* Legacy stamps could include mutable profiles. The save loader
			 * owns recovery on startup; explicit verification checks every row. */
			if (!fullVerify && !strncasecmp(rel, "save/", 5)) { st->files++; continue; }
			/* AZ: a quick (non-verify) check of a root stamp skips circuits/<AREA_NN>/ entries: each sub-pack carries its own
			 * PACK.txt, checked when that circuit is launched. Opening all 5212 files cost 175 s per race start on Azahar. */
			if (!fullVerify && (!strncmp(rel, "circuits/", 9) || !strncmp(rel, "vehicles/", 9) ||
			                    !strncmp(rel, "night/", 6))) {
				st->files++; continue;
			}
			const int verifyFile = fullVerify || (verify == PACK_VERIFY_VEHICLE && vehiclePackFile(rel));
#ifdef __3DS__
			if (!verifyFile && index && indexedSize(index, root, rel, size, &progress)) { st->files++; st->indexedFiles++; continue; }
			if (progress.cancelled) { r = fail(st, PACK_ERR_CANCELLED, rel); break; }
#endif
			r = checkFile(root, rel, (uint32_t)crc, size, verifyFile, st, &progress);
			if (r == PACK_OK) st->files++;
		} else if (!strncmp(line, "end=", 4)) {
			endCount = strtol(line + 4, NULL, 10);
			ended = 1;
		}
	}
	if (r == PACK_OK && ferror(f)) r = fail(st, PACK_ERR_IO, "PACK.txt");
	if (r == PACK_OK && !packContinue(&progress)) r = fail(st, PACK_ERR_CANCELLED, "PACK.txt");
#ifdef __3DS__
	if (index) {
		st->directoryReads = index->reads;
		FSUSER_CloseArchive(index->archive);
		free(index->batch);
		free(index);
	}
#endif
	if (fclose(f) != 0 && r == PACK_OK) r = fail(st, PACK_ERR_IO, "PACK.txt");
#ifdef __3DS__
	free(stampBuffer);
#endif
	if (r != PACK_OK) return r;
	if (st->schema < 0) return fail(st, PACK_ERR_BAD_STAMP, "schema");
	if (!ended || endCount != (long)st->files) return fail(st, PACK_ERR_BAD_STAMP, "end (stamp truncated)");
	if ((st->parts & required) != required) {
		unsigned miss = required & ~st->parts;
		const char *m = (miss & PACK_PART_CORE) ? "core" : (miss & PACK_PART_FRONTEND) ? "frontend" : "audio";
		return fail(st, PACK_ERR_MISSING_PART, m);
	}
	if (!packContinue(&progress)) return fail(st, PACK_ERR_CANCELLED, "PACK.txt");
	st->result = PACK_OK;
	return PACK_OK;
}

const char *packResultName(PackResult r)
{
	static const char *n[] = {"ok", "no-stamp", "bad-stamp", "too-old", "too-new", "missing-file",
	                          "size-mismatch", "corrupt", "unsafe-path", "missing-part", "io-error", "cancelled"};
	return (unsigned)r < sizeof n / sizeof n[0] ? n[r] : "unknown";
}

void packMessage(const PackStatus *st, char *out, size_t n)
{
	switch (st->result) {
	case PACK_OK: snprintf(out, n, "Asset pack %s OK (schema %d, %u files)", st->packId, st->schema, st->files); break;
	case PACK_ERR_NO_STAMP: snprintf(out, n, "No asset pack found (PACK.txt). Run tools/pack_all.py and copy it to sd:/3ds/msr3ds/"); break;
	case PACK_ERR_BAD_STAMP: snprintf(out, n, "Asset pack stamp damaged (%s). Re-copy the pack", st->detail); break;
	case PACK_ERR_TOO_OLD: snprintf(out, n, "Asset pack schema %d is older than this loader (needs %d-%d). Rebuild the pack", st->schema, PACKSTAMP_LOADER_MIN, PACKSTAMP_LOADER_MAX); break;
	case PACK_ERR_TOO_NEW: snprintf(out, n, "Asset pack schema %d is newer than this loader (supports %d-%d). Update msr3ds.3dsx", st->schema, PACKSTAMP_LOADER_MIN, PACKSTAMP_LOADER_MAX); break;
	case PACK_ERR_MISSING_FILE: snprintf(out, n, "Asset missing: %s. Re-copy the pack", st->detail); break;
	case PACK_ERR_SIZE: snprintf(out, n, "Asset size mismatch: %s. Re-copy the pack", st->detail); break;
	case PACK_ERR_CRC: snprintf(out, n, "Asset corrupt (CRC): %s. Re-copy the pack", st->detail); break;
	case PACK_ERR_PATH: snprintf(out, n, "Asset pack lists unsafe path: %s", st->detail); break;
	case PACK_ERR_MISSING_PART: snprintf(out, n, "Asset pack lacks the %s part. Rebuild with tools/pack_all.py", st->detail); break;
	case PACK_ERR_IO: snprintf(out, n, "SD read failed. Check the card and retry. File: %s", st->detail); break;
	case PACK_ERR_CANCELLED: snprintf(out, n, "Asset pack check cancelled. File: %s", st->detail); break;
	}
}

#ifdef MSR_PACK_STRICT   /* make PACK_STRICT=1: the console candidate */
#define PACK_REV_STRICT 1
#else
#define PACK_REV_STRICT 0
#endif

static void readRevision(const char *root, PackRevReport *r)
{
	char path[320], line[256];
	snprintf(path, sizeof path, "%sPACK.txt", root);
	FILE *f = fopen(path, "rb");
	if (!f) return;
	int seen = 0;
	bool bad = false;
	/* The two lines are header lines: stop at the first file row, never read the whole stamp. */
	for (int i = 0; i < 16 && fgets(line, sizeof line, f); i++) {
		line[strcspn(line, "\r\n")] = '\0';
		if (!i && strncmp(line, "MSRPACK ", 8)) break;
		if (!strncmp(line, "file=", 5) || !strncmp(line, "end=", 4)) break;
		if (!strncmp(line, "data_rev=", 9)) {
			const char *v = line + 9;
			size_t n = strspn(v, "0123456789");
			if (!n || n > 6 || v[n] || v[0] == '0') bad = true;   /* as pack_all.py verify */
			else r->found = atoi(v);
			seen++;
		} else if (!strncmp(line, "built_from=", 11)) {
			const char *v = line + 11;
			if (strlen(v) == 8 && strspn(v, "0123456789abcdef") == 8) copyBounded(r->builtFrom, sizeof r->builtFrom, v);
		}
	}
	fclose(f);
	if (bad || seen > 1) {
		r->found = 0;
		r->state = PACK_REV_MALFORMED;
	} else if (seen) {
		r->state = r->found == PACK_DATA_REV ? PACK_REV_SAME : r->found < PACK_DATA_REV ? PACK_REV_OLDER : PACK_REV_NEWER;
	}
}

bool packRevCheck(const char *root, PackRevReport *r)
{
	static const char *const names[] = {"same", "missing", "older", "newer", "malformed"};
	memset(r, 0, sizeof *r);
	r->state = PACK_REV_MISSING;
	readRevision(root, r);
	char pack[16];
	if (r->found) snprintf(pack, sizeof pack, "%d", r->found);
	else copyBounded(pack, sizeof pack, r->state == PACK_REV_MALFORMED ? "unreadable" : "none");
	snprintf(r->log, sizeof r->log, "PACK REV %s pack=%s build=%d strict=%d built_from=%s", names[r->state], pack,
	         PACK_DATA_REV, PACK_REV_STRICT, r->builtFrom[0] ? r->builtFrom : "-");
	if (r->state == PACK_REV_SAME) return false;
	snprintf(r->notice, sizeof r->notice, "Pack data_rev %s, build needs %d", pack, PACK_DATA_REV);
	if (!PACK_REV_STRICT) return false;
	snprintf(r->refusal, sizeof r->refusal,
	         "Asset pack does not fit this build.\n"
	         "Pack data_rev: %s\nBuild needs data_rev: %d\n%s",
	         pack, PACK_DATA_REV,
	         r->state == PACK_REV_NEWER
	             ? "Copy the msr3ds.3dsx made for this\npack to the SD card."
	             : "Rebuild the pack with this build's\ntools/pack_all.py and copy it to\nsd:/3ds/msr3ds/ again.");
	return true;
}
