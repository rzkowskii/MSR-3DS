#ifndef MSR_SAVES_VMS_H
#define MSR_SAVES_VMS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "saves_profile.h"

/* VMS container exactly as the Dreamcast BUP writer lays it out (MSR.BIN
 * 0x8c123e20..0x8c123f62): 0x00 VMS description[16] (space padded),
 * 0x10 DC description[32], 0x30 application[16] (NUL padded), 0x40 u16 icon
 * count, 0x42 u16 animation speed, 0x44 u16 eyecatch type, 0x46 u16 CRC,
 * 0x48 u32 data size, 0x60 palette[32], icons (0x200 each), data.
 * CRC = 0x8c12411c: CRC-16 poly 0x1021, init 0, no final xor, over the file
 * length 0x80 + icons*0x200 + data size (eyecatch type 0) with the CRC field 0.
 *
 * Port extension (not part of the Dreamcast file): a 3DS file is the VMS
 * image followed by an "M3DS" trailer. Version 1 stores settings. Version 2
 * adds carried Kudos and per-race progress. Version 3 binds the Chapter
 * catalog. Version 4 adds the Time Attack record catalog. Version 5 adds
 * the route availability catalog and allows a zero Time Attack catalog ID.
 * Version 6 adds the score of each race's "Record" entry (written only once
 * one exists; older builds do not read it).
 * The VMS image stays exportable. */

#define SAVES_VMS_HEADER     0x80u
#define SAVES_VMS_ICON_BYTES 0x200u
#define SAVES_VMS_ICONS      1u   /* MSRSINGL.SAV, qa/evidence/VMU-single-player.md */
#define SAVES_VMS_ART_BYTES  (32u + SAVES_VMS_ICON_BYTES)
#define SAVES_VMS_FILE_BYTES (SAVES_VMS_HEADER + SAVES_VMS_ICONS * SAVES_VMS_ICON_BYTES + SAVES_DATA_SIZE)

#define SAVES_SETTINGS_VERSION 1u
#define SAVES_PROGRESS_VERSION 2u
#define SAVES_CATALOG_VERSION 3u
#define SAVES_TIME_ATTACK_VERSION 4u
#define SAVES_ROUTE_CATALOG_VERSION 5u
#define SAVES_RECORD_SCORE_VERSION 6u  /* v5 payload plus one f32 per race (quiet NaN = none) */
typedef struct {
    uint32_t bestLapMs;       /* 0 when absent */
    float score;              /* exact saved contribution from a verified live result */
    bool scoreKnown;
} SavesRaceProgress;

typedef struct {
    uint8_t language;        /* 1 English, 2 German, 3 French, 4 Spanish, 0 Japanese (text table ids) */
    uint8_t units;           /* 0 miles/MPH, 1 metric */
    uint8_t defaultCamera;
    uint8_t transmission;    /* 0 automatic, 1 manual */
    uint8_t abs;             /* 0 off, 1 on */
    uint8_t inGameMap;       /* 0 off, 1 on */
    uint8_t musicVolume;     /* 0..10 */
    uint8_t sfxVolume;       /* 0..10 */
    uint8_t engineVolume;    /* 0..10 */
    uint8_t stereo3d;        /* 0 off, 1 on */
    int8_t chosenCar;        /* garage slot preferred on boot, -1 none */
    uint8_t reserved[21];    /* 0: sound, 1..8: Garage variant, 9: layout, 10..20: car catalog */
    bool progressPresent;
    float carriedKudos;      /* score not represented by the verified entries */
    SavesRaceProgress progress[SAVES_RACES];
    uint64_t catalogId;      /* 0 in older unbound profiles */
    uint64_t timeAttackCatalogId;
    uint64_t routeCatalogId;
    /* Kudos score of the "Record" table entry (P+0x5f74) of each race: the original rescored the
     * record bytes (0x8c06c4e0), the port keeps the score they had when they were stored. */
    float recordScore[SAVES_RACES];
    bool recordScoreKnown[SAVES_RACES];
} SavesSettings;

#define SAVES_SETTINGS_BYTES 32u
#define SAVES_PROGRESS_ROW_BYTES 9u
#define SAVES_PROGRESS_PAYLOAD_BYTES (SAVES_SETTINGS_BYTES + 4u + SAVES_RACES * SAVES_PROGRESS_ROW_BYTES)
#define SAVES_CATALOG_PAYLOAD_BYTES (SAVES_PROGRESS_PAYLOAD_BYTES + 8u)
#define SAVES_TRAILER_BYTES  (12u + SAVES_SETTINGS_BYTES)   /* version 1: header, payload, CRC, pad */
#define SAVES_FILE_BYTES     (SAVES_VMS_FILE_BYTES + SAVES_TRAILER_BYTES)
#define SAVES_FILE_V2_BYTES  (SAVES_VMS_FILE_BYTES + 12u + SAVES_PROGRESS_PAYLOAD_BYTES)
#define SAVES_FILE_V3_BYTES  (SAVES_VMS_FILE_BYTES + 12u + SAVES_CATALOG_PAYLOAD_BYTES)
#define SAVES_TIME_ATTACK_PAYLOAD_BYTES (SAVES_CATALOG_PAYLOAD_BYTES + 8u)
#define SAVES_FILE_V4_BYTES  (SAVES_VMS_FILE_BYTES + 12u + SAVES_TIME_ATTACK_PAYLOAD_BYTES)
#define SAVES_ROUTE_CATALOG_PAYLOAD_BYTES (SAVES_TIME_ATTACK_PAYLOAD_BYTES + 8u)
#define SAVES_FILE_V5_BYTES  (SAVES_VMS_FILE_BYTES + 12u + SAVES_ROUTE_CATALOG_PAYLOAD_BYTES)
#define SAVES_RECORD_SCORE_PAYLOAD_BYTES (SAVES_ROUTE_CATALOG_PAYLOAD_BYTES + SAVES_RACES * 4u)
#define SAVES_FILE_MAX_BYTES (SAVES_VMS_FILE_BYTES + 12u + SAVES_RECORD_SCORE_PAYLOAD_BYTES)

uint16_t savesCrc16(const uint8_t *buf, size_t len);
void savesSettingsDefault(SavesSettings *s);
/* The settings payload retains the binding through older native readers and writers. */
uint64_t savesCarCatalogId(const SavesSettings *s);
bool savesBindCarCatalog(SavesSettings *s, uint64_t id);
bool savesCanReplaceCarCatalog(const SavesSettings *previous, const SavesSettings *next);

/* Set once at boot before using the save store. Copies the palette and icon.
 * NULL or invalid art selects the previous blank-icon format. */
bool savesVmsSetIcon(const uint8_t *art, size_t len);

/* Build the VMS image (SAVES_VMS_FILE_BYTES) for a prepared profile. */
size_t savesVmsBuild(const SavesProfile *p, uint8_t *out, size_t cap);

typedef enum {
    SAVES_PARSE_OK = 0, SAVES_PARSE_SHORT, SAVES_PARSE_HEADER, SAVES_PARSE_CRC,
    SAVES_PARSE_LAYOUT, SAVES_PARSE_TRAILER
} SavesParseStatus;

/* Parse any VMS image with any icon count (VMU import path). */
SavesParseStatus savesVmsParse(const uint8_t *buf, size_t len, SavesProfile *out, size_t *consumed);

/* Full 3DS file = VMS image + trailer. Use SAVES_FILE_MAX_BYTES for capacity. */
size_t savesFileBuild(const SavesProfile *p, const SavesSettings *s, uint8_t *out, size_t cap);
/* strict: requires the trailer (files the port wrote); otherwise a bare VMS
 * image is accepted and *s gets the original settings overlaid on port defaults. */
SavesParseStatus savesFileParse(const uint8_t *buf, size_t len, bool strict, SavesProfile *p, SavesSettings *s);

#endif
