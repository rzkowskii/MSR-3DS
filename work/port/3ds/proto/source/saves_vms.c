#include "saves_vms.h"
#include "settings_msr.h"
#include <math.h>
#include <string.h>

/* Each entry advances its index in the high byte by eight MSB-first
 * CRC-16 steps (polynomial 0x1021). The low byte advances by eight shifts. */
static const uint16_t crc16Byte[256] = {
    0x0000, 0x1021, 0x2042, 0x3063, 0x4084, 0x50a5, 0x60c6, 0x70e7,
    0x8108, 0x9129, 0xa14a, 0xb16b, 0xc18c, 0xd1ad, 0xe1ce, 0xf1ef,
    0x1231, 0x0210, 0x3273, 0x2252, 0x52b5, 0x4294, 0x72f7, 0x62d6,
    0x9339, 0x8318, 0xb37b, 0xa35a, 0xd3bd, 0xc39c, 0xf3ff, 0xe3de,
    0x2462, 0x3443, 0x0420, 0x1401, 0x64e6, 0x74c7, 0x44a4, 0x5485,
    0xa56a, 0xb54b, 0x8528, 0x9509, 0xe5ee, 0xf5cf, 0xc5ac, 0xd58d,
    0x3653, 0x2672, 0x1611, 0x0630, 0x76d7, 0x66f6, 0x5695, 0x46b4,
    0xb75b, 0xa77a, 0x9719, 0x8738, 0xf7df, 0xe7fe, 0xd79d, 0xc7bc,
    0x48c4, 0x58e5, 0x6886, 0x78a7, 0x0840, 0x1861, 0x2802, 0x3823,
    0xc9cc, 0xd9ed, 0xe98e, 0xf9af, 0x8948, 0x9969, 0xa90a, 0xb92b,
    0x5af5, 0x4ad4, 0x7ab7, 0x6a96, 0x1a71, 0x0a50, 0x3a33, 0x2a12,
    0xdbfd, 0xcbdc, 0xfbbf, 0xeb9e, 0x9b79, 0x8b58, 0xbb3b, 0xab1a,
    0x6ca6, 0x7c87, 0x4ce4, 0x5cc5, 0x2c22, 0x3c03, 0x0c60, 0x1c41,
    0xedae, 0xfd8f, 0xcdec, 0xddcd, 0xad2a, 0xbd0b, 0x8d68, 0x9d49,
    0x7e97, 0x6eb6, 0x5ed5, 0x4ef4, 0x3e13, 0x2e32, 0x1e51, 0x0e70,
    0xff9f, 0xefbe, 0xdfdd, 0xcffc, 0xbf1b, 0xaf3a, 0x9f59, 0x8f78,
    0x9188, 0x81a9, 0xb1ca, 0xa1eb, 0xd10c, 0xc12d, 0xf14e, 0xe16f,
    0x1080, 0x00a1, 0x30c2, 0x20e3, 0x5004, 0x4025, 0x7046, 0x6067,
    0x83b9, 0x9398, 0xa3fb, 0xb3da, 0xc33d, 0xd31c, 0xe37f, 0xf35e,
    0x02b1, 0x1290, 0x22f3, 0x32d2, 0x4235, 0x5214, 0x6277, 0x7256,
    0xb5ea, 0xa5cb, 0x95a8, 0x8589, 0xf56e, 0xe54f, 0xd52c, 0xc50d,
    0x34e2, 0x24c3, 0x14a0, 0x0481, 0x7466, 0x6447, 0x5424, 0x4405,
    0xa7db, 0xb7fa, 0x8799, 0x97b8, 0xe75f, 0xf77e, 0xc71d, 0xd73c,
    0x26d3, 0x36f2, 0x0691, 0x16b0, 0x6657, 0x7676, 0x4615, 0x5634,
    0xd94c, 0xc96d, 0xf90e, 0xe92f, 0x99c8, 0x89e9, 0xb98a, 0xa9ab,
    0x5844, 0x4865, 0x7806, 0x6827, 0x18c0, 0x08e1, 0x3882, 0x28a3,
    0xcb7d, 0xdb5c, 0xeb3f, 0xfb1e, 0x8bf9, 0x9bd8, 0xabbb, 0xbb9a,
    0x4a75, 0x5a54, 0x6a37, 0x7a16, 0x0af1, 0x1ad0, 0x2ab3, 0x3a92,
    0xfd2e, 0xed0f, 0xdd6c, 0xcd4d, 0xbdaa, 0xad8b, 0x9de8, 0x8dc9,
    0x7c26, 0x6c07, 0x5c64, 0x4c45, 0x3ca2, 0x2c83, 0x1ce0, 0x0cc1,
    0xef1f, 0xff3e, 0xcf5d, 0xdf7c, 0xaf9b, 0xbfba, 0x8fd9, 0x9ff8,
    0x6e17, 0x7e36, 0x4e55, 0x5e74, 0x2e93, 0x3eb2, 0x0ed1, 0x1ef0,
};

static uint16_t crcUpdate(uint16_t n, const uint8_t *buf, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        unsigned top = (n >> 8) ^ buf[i];
        n = (uint16_t)((n << 8) ^ crc16Byte[top]);
    }
    return n;
}

uint16_t savesCrc16(const uint8_t *buf, size_t len) { return crcUpdate(0, buf, len); }

void savesSettingsDefault(SavesSettings *s)
{
    if (!s) return;
    memset(s, 0, sizeof *s);
    s->language = 1;
    s->defaultCamera = 0;
    s->transmission = 0;
    s->abs = 1;
    s->inGameMap = 1;
    s->musicVolume = 7;   /* retail MASTER CD 70 (qa/evidence/E3-music-fade-radio.md) */
    s->sfxVolume = 10;    /* retail MASTER SFX 100 and PLAYER ENGINE 100 (qa/evidence/E1-tyre-skid.md E1-7) */
    s->engineVolume = 10;
    s->chosenCar = -1;
}

static void put16(uint8_t *b, uint16_t v) { b[0] = (uint8_t)v; b[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *b, uint32_t v) { put16(b, (uint16_t)v); put16(b + 2, (uint16_t)(v >> 16)); }
static uint16_t get16(const uint8_t *b) { return (uint16_t)(b[0] | b[1] << 8); }
static uint32_t get32(const uint8_t *b) { return (uint32_t)get16(b) | (uint32_t)get16(b + 2) << 16; }

static void putCatalogId(uint8_t *b, uint64_t id)
{
    put32(b, (uint32_t)id);
    put32(b + 4, (uint32_t)(id >> 32));
}

static uint64_t getCatalogId(const uint8_t *b)
{
    return get32(b) | ((uint64_t)get32(b + 4) << 32);
}

/* Leave the sound, Garage variant, and control layout bytes available to their callers. */
enum { CAR_BINDING_OFFSET = 10 };
static const uint8_t carBindingTag[] = {'C', 'G', '1'};
static const uint8_t emptyCarBinding[sizeof carBindingTag + sizeof(uint64_t)] = {0};

uint64_t savesCarCatalogId(const SavesSettings *s)
{
    const uint8_t *binding = s->reserved + CAR_BINDING_OFFSET;
    return memcmp(binding, carBindingTag, sizeof carBindingTag) ? 0 : getCatalogId(binding + sizeof carBindingTag);
}

bool savesBindCarCatalog(SavesSettings *s, uint64_t id)
{
    uint8_t *binding = s->reserved + CAR_BINDING_OFFSET;
    if (!id) return false;
    if (savesCarCatalogId(s) == id) return true;
    if (memcmp(binding, emptyCarBinding, sizeof emptyCarBinding)) return false;
    memcpy(binding, carBindingTag, sizeof carBindingTag);
    putCatalogId(binding + sizeof carBindingTag, id);
    return true;
}

bool savesCanReplaceCarCatalog(const SavesSettings *previous, const SavesSettings *next)
{
    /* Legacy reserved data with this tag has no slot provenance without a Chapter binding. */
    if (savesCarCatalogId(previous) && !previous->catalogId && next->catalogId) return false;
    const uint8_t *binding = previous->reserved + CAR_BINDING_OFFSET;
    return !memcmp(binding, emptyCarBinding, sizeof emptyCarBinding) ||
           !memcmp(binding, next->reserved + CAR_BINDING_OFFSET, sizeof emptyCarBinding);
}

static void putFloat(uint8_t *b, float value)
{
    uint32_t bits;
    memcpy(&bits, &value, sizeof bits);
    put32(b, bits);
}

static float getFloat(const uint8_t *b)
{
    uint32_t bits = get32(b);
    float value;
    memcpy(&value, &bits, sizeof value);
    return value;
}

static void padded(uint8_t *dst, size_t n, const char *s, uint8_t pad)
{
    memset(dst, pad, n);
    size_t l = strlen(s);
    memcpy(dst, s, l < n ? l : n);
}

static uint8_t vmsIcon[SAVES_VMS_ART_BYTES];
static bool vmsIconReady;

bool savesVmsSetIcon(const uint8_t *art, size_t len)
{
    /* The pack verifier checks SHA-256. Detect a damaged SD read here too. */
    vmsIconReady = art && len == sizeof vmsIcon && savesCrc16(art, len) == 0x7b57;
    if (vmsIconReady) memcpy(vmsIcon, art, len);
    return vmsIconReady;
}

size_t savesVmsBuild(const SavesProfile *p, uint8_t *out, size_t cap)
{
    if (!p || !out || cap < SAVES_VMS_FILE_BYTES) return 0;
    memset(out, 0, SAVES_VMS_FILE_BYTES);
    padded(out + 0x00, 16, "Single Player", ' ');           /* FUN_8c02d2fa copies 0x12/0x22 bytes */
    padded(out + 0x10, 32, "Metropolis Street Racer", ' ');
    padded(out + 0x30, 16, "MSR", 0);
    put16(out + 0x40, SAVES_VMS_ICONS);
    if (vmsIconReady) {
        put16(out + 0x42, 1);
        memcpy(out + 0x60, vmsIcon, sizeof vmsIcon);
    }
    put16(out + 0x44, 0);
    put32(out + 0x48, SAVES_DATA_SIZE);
    memcpy(out + SAVES_VMS_HEADER + SAVES_VMS_ICONS * SAVES_VMS_ICON_BYTES, p->data, SAVES_DATA_SIZE);
    put16(out + 0x46, savesCrc16(out, SAVES_VMS_FILE_BYTES));
    return SAVES_VMS_FILE_BYTES;
}

static size_t eyecatchBytes(uint16_t type)
{
    switch (type) {
    case 0: return 0;
    case 1: return 72 * 56 * 2;
    case 2: return 512 + 72 * 56;
    case 3: return 32 + 72 * 56 / 2;
    default: return (size_t)-1;
    }
}

SavesParseStatus savesVmsParse(const uint8_t *buf, size_t len, SavesProfile *out, size_t *consumed)
{
    if (!buf || len < SAVES_VMS_HEADER) return SAVES_PARSE_SHORT;
    size_t eye = eyecatchBytes(get16(buf + 0x44));
    if (eye == (size_t)-1) return SAVES_PARSE_HEADER;
    size_t off = SAVES_VMS_HEADER + (size_t)get16(buf + 0x40) * SAVES_VMS_ICON_BYTES + eye;
    uint32_t size = get32(buf + 0x48);
    if (size > 0x20000) return SAVES_PARSE_HEADER;            /* VMU is 128 KiB */
    if (len < off + size) return SAVES_PARSE_SHORT;
    /* CRC with the field zeroed (as the BUP verify path 0x8c1240ec..0x8c1240fe does). */
    static const uint8_t zero[2] = { 0, 0 };
    uint16_t crc = crcUpdate(crcUpdate(crcUpdate(0, buf, 0x46), zero, 2), buf + 0x48, off + size - 0x48);
    if (crc != get16(buf + 0x46)) return SAVES_PARSE_CRC;
    if (!savesProfileValid(buf + off, size)) return SAVES_PARSE_LAYOUT;
    if (out) memcpy(out->data, buf + off, SAVES_DATA_SIZE);
    if (consumed) *consumed = off + size;
    return SAVES_PARSE_OK;
}

static void settingsPack(const SavesSettings *s, uint8_t b[32])
{
    memset(b, 0, 32);
    b[0] = s->language; b[1] = s->units; b[2] = s->defaultCamera; b[3] = s->transmission;
    b[4] = s->abs; b[5] = s->inGameMap; b[6] = s->musicVolume; b[7] = s->sfxVolume;
    b[8] = s->engineVolume; b[9] = s->stereo3d; b[10] = (uint8_t)s->chosenCar;
    memcpy(b + 11, s->reserved, sizeof s->reserved);
}

static void settingsUnpack(SavesSettings *s, const uint8_t b[32])
{
    s->language = b[0]; s->units = b[1]; s->defaultCamera = b[2]; s->transmission = b[3];
    s->abs = b[4]; s->inGameMap = b[5]; s->musicVolume = b[6]; s->sfxVolume = b[7];
    s->engineVolume = b[8]; s->stereo3d = b[9]; s->chosenCar = (int8_t)b[10];
    memcpy(s->reserved, b + 11, sizeof s->reserved);
}

/* V2 payload after the settings: f32 carry, then {u32 time, f32 score, u8 known}. */
static bool packProgress(const SavesSettings *s, uint8_t *b)
{
    if (!isfinite(s->carriedKudos)) return false;
    putFloat(b, s->carriedKudos);
    b += 4;
    for (int race = 0; race < SAVES_RACES; ++race, b += SAVES_PROGRESS_ROW_BYTES) {
        const SavesRaceProgress *r = &s->progress[race];
        if (r->bestLapMs >= SAVES_NO_TIME_MS || (r->scoreKnown && !isfinite(r->score))) return false;
        put32(b, r->bestLapMs);
        putFloat(b + 4, r->scoreKnown ? r->score : 0.0f);
        b[8] = r->scoreKnown;
    }
    return true;
}

static bool validProgress(const uint8_t *b)
{
    if (!isfinite(getFloat(b))) return false;
    b += 4;
    for (int race = 0; race < SAVES_RACES; ++race, b += SAVES_PROGRESS_ROW_BYTES) {
        if (get32(b) >= SAVES_NO_TIME_MS || b[8] > 1 ||
            (b[8] ? !isfinite(getFloat(b + 4)) : get32(b + 4) != 0)) return false;
    }
    return true;
}

static void unpackProgress(SavesSettings *s, const uint8_t *b)
{
    s->progressPresent = true;
    s->carriedKudos = getFloat(b);
    b += 4;
    for (int race = 0; race < SAVES_RACES; ++race, b += SAVES_PROGRESS_ROW_BYTES) {
        s->progress[race].bestLapMs = get32(b);
        s->progress[race].score = getFloat(b + 4);
        s->progress[race].scoreKnown = b[8] != 0;
    }
}

static bool anyRecordScore(const SavesSettings *s)
{
    for (int race = 0; race < SAVES_RACES; ++race)
        if (s->recordScoreKnown[race]) return true;
    return false;
}

#define SAVES_NO_RECORD_SCORE 0x7fc00000u

static bool validRecordScores(const uint8_t *b)
{
    for (int race = 0; race < SAVES_RACES; ++race, b += 4)
        if (get32(b) != SAVES_NO_RECORD_SCORE && !isfinite(getFloat(b))) return false;
    return true;
}

size_t savesFileBuild(const SavesProfile *p, const SavesSettings *s, uint8_t *out, size_t cap)
{
    if (!p || !s || !out) return 0;
    if (!s->catalogId && (savesCarCatalogId(s) || s->timeAttackCatalogId || s->routeCatalogId)) return 0;
    uint16_t version = SAVES_SETTINGS_VERSION;
    uint16_t payload = SAVES_SETTINGS_BYTES;
    if (s->catalogId && anyRecordScore(s)) {
        version = SAVES_RECORD_SCORE_VERSION;
        payload = SAVES_RECORD_SCORE_PAYLOAD_BYTES;
    } else if (s->routeCatalogId) {
        version = SAVES_ROUTE_CATALOG_VERSION;
        payload = SAVES_ROUTE_CATALOG_PAYLOAD_BYTES;
    } else if (s->timeAttackCatalogId) {
        version = SAVES_TIME_ATTACK_VERSION;
        payload = SAVES_TIME_ATTACK_PAYLOAD_BYTES;
    } else if (s->catalogId) {
        version = SAVES_CATALOG_VERSION;
        payload = SAVES_CATALOG_PAYLOAD_BYTES;
    } else if (s->progressPresent) {
        version = SAVES_PROGRESS_VERSION;
        payload = SAVES_PROGRESS_PAYLOAD_BYTES;
    }
    size_t length = SAVES_VMS_FILE_BYTES + 12u + payload;
    if (cap < length) return 0;
    if (savesVmsBuild(p, out, cap) != SAVES_VMS_FILE_BYTES) return 0;
    uint8_t *t = out + SAVES_VMS_FILE_BYTES;
    size_t crcOffset = 8u + payload;
    memcpy(t, "M3DS", 4);
    put16(t + 4, version);
    put16(t + 6, payload);
    settingsPack(s, t + 8);
    if (version != SAVES_SETTINGS_VERSION && !packProgress(s, t + 8 + SAVES_SETTINGS_BYTES)) return 0;
    if (s->catalogId) putCatalogId(t + 8 + SAVES_PROGRESS_PAYLOAD_BYTES, s->catalogId);
    if (version >= SAVES_TIME_ATTACK_VERSION)
        putCatalogId(t + 8 + SAVES_CATALOG_PAYLOAD_BYTES, s->timeAttackCatalogId);
    if (version >= SAVES_ROUTE_CATALOG_VERSION)
        putCatalogId(t + 8 + SAVES_TIME_ATTACK_PAYLOAD_BYTES, s->routeCatalogId);
    if (version == SAVES_RECORD_SCORE_VERSION) {
        uint8_t *b = t + 8 + SAVES_ROUTE_CATALOG_PAYLOAD_BYTES;
        for (int race = 0; race < SAVES_RACES; ++race, b += 4) {
            if (!s->recordScoreKnown[race]) put32(b, SAVES_NO_RECORD_SCORE);
            else if (isfinite(s->recordScore[race])) putFloat(b, s->recordScore[race]);
            else return 0;
        }
    }
    uint16_t crc = crcUpdate(version != SAVES_SETTINGS_VERSION ? get16(out + 0x46) : 0, t, crcOffset);
    put16(t + crcOffset, crc);
    put16(t + crcOffset + 2, 0);
    return length;
}

SavesParseStatus savesFileParse(const uint8_t *buf, size_t len, bool strict, SavesProfile *p, SavesSettings *s)
{
    static SavesProfile tmp;   /* AZ: 0x8404 B; static, the 3DS main stack is 32 KiB (one save op at a time) */
    size_t used = 0;
    /* A bare import derives settings from this VMS even if the caller only wants settings. */
    SavesParseStatus r = savesVmsParse(buf, len, (p || (s && !strict)) ? &tmp : NULL, &used);
    if (r != SAVES_PARSE_OK) return r;
    const uint8_t *t = NULL, *records = NULL;
    bool progress = false;
    uint64_t catalogId = 0, timeAttackCatalogId = 0, routeCatalogId = 0;
    if (len != used || strict) {
        t = buf + used;
        size_t trailerSize = len - used;
        if (trailerSize < 12 || memcmp(t, "M3DS", 4)) return SAVES_PARSE_TRAILER;
        uint16_t version = get16(t + 4);
        uint16_t payload = get16(t + 6);
        uint16_t expectedPayload;
        switch (version) {
        case SAVES_SETTINGS_VERSION: expectedPayload = SAVES_SETTINGS_BYTES; break;
        case SAVES_PROGRESS_VERSION: expectedPayload = SAVES_PROGRESS_PAYLOAD_BYTES; break;
        case SAVES_CATALOG_VERSION: expectedPayload = SAVES_CATALOG_PAYLOAD_BYTES; break;
        case SAVES_TIME_ATTACK_VERSION: expectedPayload = SAVES_TIME_ATTACK_PAYLOAD_BYTES; break;
        case SAVES_ROUTE_CATALOG_VERSION: expectedPayload = SAVES_ROUTE_CATALOG_PAYLOAD_BYTES; break;
        case SAVES_RECORD_SCORE_VERSION: expectedPayload = SAVES_RECORD_SCORE_PAYLOAD_BYTES; break;
        default: return SAVES_PARSE_TRAILER;
        }
        if (payload != expectedPayload || trailerSize != 12u + payload) return SAVES_PARSE_TRAILER;
        progress = version != SAVES_SETTINGS_VERSION;
        size_t crcOffset = 8u + payload;
        uint16_t crc = crcUpdate(progress ? get16(buf + 0x46) : 0, t, crcOffset);
        if (get16(t + crcOffset) != crc || get16(t + crcOffset + 2) != 0 ||
            (progress && !validProgress(t + 8 + SAVES_SETTINGS_BYTES))) return SAVES_PARSE_TRAILER;
        if (version >= SAVES_CATALOG_VERSION) {
            catalogId = getCatalogId(t + 8 + SAVES_PROGRESS_PAYLOAD_BYTES);
            if (!catalogId) return SAVES_PARSE_TRAILER;
        }
        if (version >= SAVES_TIME_ATTACK_VERSION) {
            timeAttackCatalogId = getCatalogId(t + 8 + SAVES_CATALOG_PAYLOAD_BYTES);
            if (version == SAVES_TIME_ATTACK_VERSION && !timeAttackCatalogId) return SAVES_PARSE_TRAILER;
        }
        if (version >= SAVES_ROUTE_CATALOG_VERSION) {
            routeCatalogId = getCatalogId(t + 8 + SAVES_TIME_ATTACK_PAYLOAD_BYTES);
            if (version == SAVES_ROUTE_CATALOG_VERSION && !routeCatalogId) return SAVES_PARSE_TRAILER;
        }
        if (version == SAVES_RECORD_SCORE_VERSION) {
            if (!validRecordScores(t + 8 + SAVES_ROUTE_CATALOG_PAYLOAD_BYTES)) return SAVES_PARSE_TRAILER;
            records = t + 8 + SAVES_ROUTE_CATALOG_PAYLOAD_BYTES;
        }
    }
    if (p) *p = tmp;
    if (s) {
        savesSettingsDefault(s);
        if (t) settingsUnpack(s, t + 8);
        else msrSettingsToPort(&tmp, s, &s->reserved[9]);   /* 9: control layout byte */
        if (progress) unpackProgress(s, t + 8 + SAVES_SETTINGS_BYTES);
        s->catalogId = catalogId;
        s->timeAttackCatalogId = timeAttackCatalogId;
        s->routeCatalogId = routeCatalogId;
        for (int race = 0; records && race < SAVES_RACES; ++race) {
            s->recordScoreKnown[race] = get32(records + 4 * race) != SAVES_NO_RECORD_SCORE;
            if (s->recordScoreKnown[race]) s->recordScore[race] = getFloat(records + 4 * race);
        }
    }
    return SAVES_PARSE_OK;
}
