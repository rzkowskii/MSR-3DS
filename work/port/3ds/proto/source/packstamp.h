/* Pack version stamp + loader compatibility check (lane 6.4). Clean-room, no retail data. */
#ifndef PACKSTAMP_H
#define PACKSTAMP_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "load_progress.h"
#include "pack_rev.h"

#define PACKSTAMP_FORMAT 1          /* layout of PACK.txt itself */
#define PACKSTAMP_LOADER_MIN 1      /* oldest pack schema this loader accepts */
#define PACKSTAMP_LOADER_MAX 1      /* newest pack schema this loader accepts */

typedef enum {
	PACK_OK = 0,
	PACK_ERR_NO_STAMP,        /* PACK.txt missing: pack not installed or pre-6.4 pack */
	PACK_ERR_BAD_STAMP,       /* header malformed */
	PACK_ERR_TOO_OLD,         /* schema < loader min: rebuild the pack */
	PACK_ERR_TOO_NEW,         /* schema > loader max: update the loader */
	PACK_ERR_MISSING_FILE,    /* listed file absent */
	PACK_ERR_SIZE,            /* listed file differs from its declared size */
	PACK_ERR_CRC,             /* listed file content differs (corrupt) */
	PACK_ERR_PATH,            /* unsafe path in stamp */
	PACK_ERR_MISSING_PART,    /* a required part (core/frontend/audio) is absent */
	PACK_ERR_IO,             /* the stamp or a listed file could not be read */
	PACK_ERR_CANCELLED       /* the caller stopped the check */
} PackResult;

typedef struct {
	int schema;
	unsigned parts;           /* bit0 core, bit1 frontend, bit2 audio */
	char packId[17];          /* first 16 hex of pack sha256 */
	unsigned files;
	unsigned indexedFiles;    /* sizes confirmed by the SD directory fast path */
	unsigned directoryReads;  /* SD directory read requests, including EOF and retry */
	PackResult result;
	char detail[160];         /* file name or field that failed */
} PackStatus;

#define PACK_PART_CORE 1u
#define PACK_PART_FRONTEND 2u
#define PACK_PART_AUDIO 4u

enum { PACK_VERIFY_SIZE = 0, PACK_VERIFY_ALL = 1, PACK_VERIFY_VEHICLE = 2 };

uint32_t packCrc32(uint32_t crc, const void *data, size_t len);
/* root ends with '/'. Vehicle mode CRC-checks the selected pack's vehicle
 * files and uses the fast presence/size check for unrelated assets. */
PackResult packCheck(const char *root, unsigned requiredParts, int verifyContent, PackStatus *st);
PackResult packCheckWithProgress(const char *root, unsigned requiredParts, int verifyContent, PackStatus *st,
                                LoadContinue keepGoing, void *context);
/* Human-readable one/two-line message for the bottom screen. */
const char *packResultName(PackResult r);
void packMessage(const PackStatus *st, char *out, size_t n);

/* Data revision of the pack ROOT stamp (pack_rev.h): "data_rev=<n>" and "built_from=<8 hex>" after pack_id. */
typedef enum { PACK_REV_SAME, PACK_REV_MISSING, PACK_REV_OLDER, PACK_REV_NEWER, PACK_REV_MALFORMED } PackRevState;

typedef struct {
	PackRevState state;
	int found;            /* the pack's data_rev, 0 when missing or malformed */
	char builtFrom[9];    /* commit the pack was built from, "" when not stated; only logged */
	char log[112];        /* one line for msr.log */
	char notice[48];      /* one warning line for the screen, "" when there is nothing to warn about */
	char refusal[240];    /* whole-screen message, lines of at most 39 characters; "" unless the build refuses */
} PackRevReport;

/* Reads the header of <root>PACK.txt (root ends with '/'). True when this build must not use the pack: only a
 * PACK_STRICT=1 build, for a revision that is missing, malformed or different. */
bool packRevCheck(const char *root, PackRevReport *out);
#endif
