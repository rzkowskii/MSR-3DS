#include "handheld_store.h"
#include "packstamp.h"
#include <stdio.h>
#include <string.h>

/* A and B alternate. The current file is never opened for writing. An interrupted write
 * either produces a complete newer record or leaves the last good settings in effect. */
static const uint8_t magic[] = {'M', 'S', 'R', '3', 'D', 'S', 1};
enum { RECORD_BYTES = 16 };
typedef struct {
	char path[SAVES_PATH_MAX];
	uint32_t generation;
	uint8_t choices;
	enum { EMPTY, VALID, DAMAGED, PROTECTED } state;
} Slot;

static uint32_t get32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void put32(uint8_t *p, uint32_t n)
{
	for (unsigned i = 0; i < 4; i++) p[i] = (uint8_t)(n >> (8 * i));
}

static void readSlot(const SavesFs *fs, const char *root, Slot *slot, int index)
{
	slot->state = PROTECTED;
	int n = snprintf(slot->path, sizeof slot->path, "%ssave/3DSSET%d.CFG", root, index);
	if (n <= 0 || (size_t)n >= sizeof slot->path) return;
	uint8_t raw[RECORD_BYTES];
	size_t size = 0;
	SavesFsStatus r = fs->readAll(fs->user, slot->path, raw, sizeof raw, &size);
	if (r == SAVES_FS_NOENT) { slot->state = EMPTY; return; }
	if (r != SAVES_FS_OK || size > sizeof raw || memcmp(raw, magic, size < sizeof magic ? size : sizeof magic)) return;
	slot->state = DAMAGED;
	if (size != sizeof raw || get32(raw + 12) != packCrc32(0, raw, 12)) return;
	for (int i = 0; i < 8; i += 2) if (((raw[7] >> i) & 3) == 3) return;
	slot->choices = raw[7];
	slot->generation = get32(raw + 8);
	slot->state = VALID;
}

static int latest(const SavesFs *fs, const char *root, Slot pair[2])
{
	for (int i = 0; i < 2; i++) readSlot(fs, root, &pair[i], i);
	if (pair[0].state != VALID) return pair[1].state == VALID ? 1 : -1;
	if (pair[1].state != VALID) return 0;
	const uint32_t distance = pair[1].generation - pair[0].generation;
	return distance != 0 && distance < 0x80000000u;
}

bool handheldLoad(const SavesFs *fs, const char *root, HandheldPrefs *prefs)
{
	Slot pair[2];
	const int current = latest(fs, root, pair);
	if (current < 0) return false;
	const unsigned b = pair[current].choices;
	*prefs = (HandheldPrefs){.screenSet = (b & 3) != 0, .wide = (b & 3) == 2, .night = (b >> 2) & 3,
	                         .pad = (b >> 4) & 3, .pedals = b >> 6};
	return true;
}

/* Keep incomplete writes for inspection. Never move unknown or newer formats. */
static bool setAside(const SavesFs *fs, const char *path)
{
	char aside[SAVES_PATH_MAX];
	for (unsigned i = 1; i <= 99; i++) {
		int n = snprintf(aside, sizeof aside, "%s.bad%u", path, i);
		if (n <= 0 || (size_t)n >= sizeof aside) return false;
		SavesFsStatus r = fs->renameFile(fs->user, path, aside);
		if (r != SAVES_FS_EXISTS) return r == SAVES_FS_OK;
	}
	return false;
}

bool handheldSave(const SavesFs *fs, const char *root, const HandheldPrefs *prefs)
{
	if (prefs->night > 2 || prefs->pad > 2 || prefs->pedals > 2) return false;
	char dir[SAVES_PATH_MAX];
	int n = snprintf(dir, sizeof dir, "%ssave", root);
	if (n <= 0 || (size_t)n >= sizeof dir) return false;
	SavesFsStatus status = fs->makeDir(fs->user, dir);
	if (status != SAVES_FS_OK && status != SAVES_FS_EXISTS) return false;

	Slot pair[2];
	const int current = latest(fs, root, pair);
	if (pair[0].state == PROTECTED || pair[1].state == PROTECTED) return false;
	/* An original 2DS cannot edit resolution. Leave any wider console's choice intact. */
	unsigned screen = current < 0 ? 0 : pair[current].choices & 3;
	if (prefs->screenSet) screen = prefs->wide ? 2 : 1;
	const uint8_t choices = (uint8_t)(screen | prefs->night << 2 | prefs->pad << 4 | prefs->pedals << 6);
	if (current >= 0 && pair[current].choices == choices) return true;

	uint8_t data[RECORD_BYTES], check[RECORD_BYTES];
	memcpy(data, magic, sizeof magic);
	data[7] = choices;
	put32(data + 8, current < 0 ? 1 : pair[current].generation + 1);
	put32(data + 12, packCrc32(0, data, 12));
	const int spare = current < 0 ? (pair[0].state == EMPTY ? 0 : 1) : 1 - current;
	const Slot *next = &pair[spare];
	if (next->state == DAMAGED && !setAside(fs, next->path)) return false;
	if (next->state == VALID && fs->removeFile(fs->user, next->path) != SAVES_FS_OK) return false;
	if (fs->writeNew(fs->user, next->path, data, sizeof data) != SAVES_FS_OK) return false;
	size_t size = 0;
	return fs->readAll(fs->user, next->path, check, sizeof check, &size) == SAVES_FS_OK &&
	       size == sizeof data && !memcmp(data, check, size);
}
