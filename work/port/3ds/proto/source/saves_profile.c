#include "saves_profile.h"
#include "settings_msr.h"
#include <string.h>

static const size_t NAME_OFF[3] = { SAVES_OFF_FIRST_NAME, SAVES_OFF_SECOND_NAME, SAVES_OFF_NICKNAME };

uint32_t savesGetU32(const SavesProfile *p, size_t off)
{
    if (!p || off > SAVES_DATA_SIZE - 4) return 0;
    const uint8_t *b = p->data + off;
    return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}

void savesSetU32(SavesProfile *p, size_t off, uint32_t v)
{
    if (!p || off > SAVES_DATA_SIZE - 4) return;
    uint8_t *b = p->data + off;
    b[0] = (uint8_t)v; b[1] = (uint8_t)(v >> 8); b[2] = (uint8_t)(v >> 16); b[3] = (uint8_t)(v >> 24);
}

int32_t savesGetI32(const SavesProfile *p, size_t off) { return (int32_t)savesGetU32(p, off); }
void savesSetI32(SavesProfile *p, size_t off, int32_t v) { savesSetU32(p, off, (uint32_t)v); }

float savesGetF32(const SavesProfile *p, size_t off)
{
    uint32_t u = savesGetU32(p, off);
    float f;
    memcpy(&f, &u, 4);
    return f;
}

void savesSetF32(SavesProfile *p, size_t off, float v)
{
    uint32_t u;
    memcpy(&u, &v, 4);
    savesSetU32(p, off, u);
}

static void putName(uint8_t *dst, const char *s)
{
    memset(dst, 0, SAVES_NAME_BYTES);
    if (!s) return;
    size_t n = strlen(s);
    memcpy(dst, s, n < SAVES_NAME_BYTES ? n : SAVES_NAME_BYTES);
}

void savesProfileNew(SavesProfile *p, const char *first, const char *second, const char *nick)
{
    if (!p) return;
    memset(p->data, 0, sizeof p->data);
    savesSetU32(p, SAVES_OFF_SIZE, SAVES_DATA_SIZE);
    savesSetU32(p, SAVES_OFF_VERSION, SAVES_DATA_VERSION);
    memcpy(p->data + SAVES_OFF_SUMMARY_NAME, "KATS SATO", 10);
    putName(p->data + SAVES_OFF_FIRST_NAME, first);
    putName(p->data + SAVES_OFF_SECOND_NAME, second);
    putName(p->data + SAVES_OFF_NICKNAME, nick);
    savesSetI32(p, SAVES_OFF_HIRED_CAR, -1);
    savesSetI32(p, SAVES_OFF_CURRENT_SLOT, -1);
    for (int i = 0; i < SAVES_RACES; i++) savesSetI32(p, SAVES_OFF_RACES + 16u * (size_t)i + 4, SAVES_NO_TIME_MS);
    for (int i = 0; i < SAVES_GARAGE_SLOTS; i++) savesSetI32(p, SAVES_OFF_SUMMARY_GARAGE + 4u * (size_t)i, -1);
    for (int i = 0; i < SAVES_PAST_CARS; i++) p->data[SAVES_OFF_PAST_CARS + 0x18u * (size_t)i] = (uint8_t)-1;
    for (int i = 0; i < 5; i++) savesSetI32(p, SAVES_OFF_QUICK_OPP_CAR + 4u * (size_t)i, -1);
    msrSettingsInit(p);
}

bool savesProfileValid(const uint8_t *data, size_t len)
{
    if (!data || len != SAVES_DATA_SIZE) return false;
    uint32_t size = (uint32_t)data[0] | (uint32_t)data[1] << 8 | (uint32_t)data[2] << 16 | (uint32_t)data[3] << 24;
    uint32_t ver = (uint32_t)data[4] | (uint32_t)data[5] << 8 | (uint32_t)data[6] << 16 | (uint32_t)data[7] << 24;
    return size == SAVES_DATA_SIZE && ver == SAVES_DATA_VERSION;
}

bool savesProfileFromBytes(SavesProfile *p, const uint8_t *data, size_t len)
{
    if (!p || !savesProfileValid(data, len)) return false;
    memcpy(p->data, data, SAVES_DATA_SIZE);
    return true;
}

float savesKudos(const SavesProfile *p) { return savesGetF32(p, SAVES_OFF_KUDOS); }
float savesKudosDiscarded(const SavesProfile *p) { return savesGetF32(p, SAVES_OFF_KUDOS_DISCARDED); }
int32_t savesJokers(const SavesProfile *p) { return savesGetI32(p, SAVES_OFF_JOKERS); }
float savesNextJoker(const SavesProfile *p) { return savesGetF32(p, SAVES_OFF_NEXT_JOKER); }
int32_t savesHighestChapter(const SavesProfile *p) { return savesGetI32(p, SAVES_OFF_HIGHEST_CHAPTER); }

bool savesRaceGet(const SavesProfile *p, int race, SavesRaceRecord *out)
{
    if (!p || !out || race < 0 || race >= SAVES_RACES) return false;
    size_t o = SAVES_OFF_RACES + 16u * (size_t)race;
    const uint8_t *b = p->data + o;
    memset(out, 0, sizeof *out);
    out->flags = b[0];
    out->driver = b[1];
    out->target100 = (int16_t)(uint16_t)(b[2] | b[3] << 8);
    out->value4 = savesGetI32(p, o + 4);
    out->style = (uint16_t)(b[8] | b[9] << 8);
    out->penaltyA = b[10];
    out->penaltyB = b[11];
    out->extra = savesGetU32(p, o + 12);
    return true;
}

bool savesRaceSet(SavesProfile *p, int race, const SavesRaceRecord *r)
{
    if (!p || !r || race < 0 || race >= SAVES_RACES) return false;
    size_t o = SAVES_OFF_RACES + 16u * (size_t)race;
    uint8_t *b = p->data + o;
    b[0] = r->flags;
    b[1] = r->driver;
    b[2] = (uint8_t)((uint16_t)r->target100); b[3] = (uint8_t)((uint16_t)r->target100 >> 8);
    savesSetI32(p, o + 4, r->value4);
    b[8] = (uint8_t)r->style; b[9] = (uint8_t)(r->style >> 8);
    b[10] = r->penaltyA;
    b[11] = r->penaltyB;
    savesSetU32(p, o + 12, r->extra);
    return true;
}

uint8_t savesRaceFlags(const SavesProfile *p, int race)
{
    if (!p || race < 0 || race >= SAVES_RACES) return 0;
    return p->data[SAVES_OFF_RACES + 16u * (size_t)race];
}

bool savesDriverNameGet(const SavesProfile *p, int race, char out[SAVES_NAME_BYTES + 1])
{
    if (!p || !out || race < 0 || race >= SAVES_RACES) return false;
    memcpy(out, p->data + SAVES_OFF_DRIVER_NAMES + 12u * (size_t)race, SAVES_NAME_BYTES);
    out[SAVES_NAME_BYTES] = 0;
    return true;
}

bool savesDriverNameSet(SavesProfile *p, int race, const char *name)
{
    if (!p || race < 0 || race >= SAVES_RACES) return false;
    putName(p->data + SAVES_OFF_DRIVER_NAMES + 12u * (size_t)race, name);
    return true;
}

int32_t savesTimeAttackBest(const SavesProfile *p, int race)
{
    SavesRaceRecord record;
    if (!savesRaceGet(p, race, &record) || !(record.flags & 8) ||
        record.value4 <= 0 || record.value4 >= SAVES_NO_TIME_MS) return 0;
    return record.value4;
}

void savesTimeAttackDetails(const SavesProfile *p, int race, int split,
                            char driver[SAVES_NAME_BYTES + 1], int32_t splits[2])
{
    const int splitCount = (SAVES_OFF_DRIVER_NAMES - SAVES_OFF_ATTACK_SPLITS) / 12;
    driver[0] = 0;
    splits[0] = splits[1] = 0;

    int32_t best = savesTimeAttackBest(p, race);
    if (!best) return;
    size_t secondary = SAVES_OFF_ATTACK_SECONDARY + 16u * (size_t)race;
    if (!(p->data[secondary] & 8) || savesGetI32(p, secondary + 4) != best) return;
    savesDriverNameGet(p, race, driver);

    if (split < 0 || split >= splitCount) return;
    size_t offset = SAVES_OFF_ATTACK_SPLITS + 12u * (size_t)split;
    if (savesGetI32(p, offset) != best) return;
    int32_t first = savesGetI32(p, offset + 8), second = savesGetI32(p, offset + 4);
    if (first <= 0 || first > second || second > best) return;
    splits[0] = first;
    splits[1] = second;
}

bool savesTimeAttackImprove(SavesProfile *p, int race, int split, const int32_t times[3],
                            uint8_t driver)
{
    const int splitCount = (SAVES_OFF_DRIVER_NAMES - SAVES_OFF_ATTACK_SPLITS) / 12;
    SavesRaceRecord record;
    if (!times || split < 0 || split >= splitCount || !savesRaceGet(p, race, &record) ||
        times[2] <= 0 || times[2] > times[1] || times[1] > times[0] ||
        times[0] >= SAVES_NO_TIME_MS) return false;

    int32_t time = times[0];
    if (record.value4 > 0 && time >= record.value4) return false;

    size_t secondary = SAVES_OFF_ATTACK_SECONDARY + 16u * (size_t)race;
    uint8_t *secondaryFlags = p->data + secondary;
    int32_t secondaryBest = savesGetI32(p, secondary + 4);
    if (secondaryBest <= 0 || time < secondaryBest) {
        *secondaryFlags |= 0x0e;
        p->data[secondary + 1] = driver;
        savesSetI32(p, secondary + 4, time);
        size_t splitOffset = SAVES_OFF_ATTACK_SPLITS + 12u * (size_t)split;
        for (unsigned i = 0; i < 3; i++) savesSetI32(p, splitOffset + 4u * i, times[i]);
        memcpy(p->data + SAVES_OFF_DRIVER_NAMES + SAVES_NAME_BYTES * (size_t)race,
               p->data + SAVES_OFF_NICKNAME, SAVES_NAME_BYTES);
    }

    record.flags |= 0x0e;
    record.driver = driver;
    record.value4 = time;
    return savesRaceSet(p, race, &record);
}

uint32_t savesChapterFlag(const SavesProfile *p, int chapter)
{
    if (chapter < 0 || chapter >= SAVES_CHAPTERS) return 0;
    return savesGetU32(p, SAVES_OFF_CHAPTER_FLAGS + 8u * (size_t)chapter);
}

uint32_t savesGroupFlags(const SavesProfile *p, int group)
{
    if (group < 0 || group >= SAVES_GROUPS) return 0;
    return savesGetU32(p, SAVES_OFF_GROUP_FLAGS + 4u * (size_t)group);
}

uint32_t savesBonusState(const SavesProfile *p, int bonus)
{
    if (bonus < 0 || bonus >= SAVES_BONUSES) return 0;
    return savesGetU32(p, SAVES_OFF_BONUS_STATE + 4u * (size_t)bonus);
}

bool savesGarageGet(const SavesProfile *p, int slot, SavesGarageSlot *out)
{
    if (!p || !out || slot < 0 || slot >= SAVES_GARAGE_SLOTS) return false;
    size_t o = SAVES_OFF_GARAGE + 0x40u * (size_t)slot;
    memset(out, 0, sizeof *out);
    out->used = savesGetI32(p, o + 0x00u);
    out->carIdent = savesGetI32(p, o + 0x04u);
    out->roofDay = savesGetI32(p, o + 0x08u);
    out->roofNight = savesGetI32(p, o + 0x0Cu);
    out->roofRain = savesGetI32(p, o + 0x10u);
    out->windowsTint = savesGetI32(p, o + 0x14u);
    out->colourIndex = savesGetI32(p, o + 0x18u);
    out->colour0 = savesGetU32(p, o + 0x1Cu);
    out->colour1 = savesGetU32(p, o + 0x20u);
    out->odometerM = savesGetF32(p, o + 0x24u);
    memcpy(out->registration, p->data + o + 0x28u, SAVES_NAME_BYTES);
    out->registration[SAVES_NAME_BYTES] = 0;
    out->transmission = savesGetI32(p, o + 0x34u);
    out->abs = savesGetI32(p, o + 0x38u);
    return true;
}

bool savesGarageSet(SavesProfile *p, int slot, const SavesGarageSlot *s)
{
    if (!p || !s || slot < 0 || slot >= SAVES_GARAGE_SLOTS) return false;
    size_t o = SAVES_OFF_GARAGE + 0x40u * (size_t)slot;
    savesSetI32(p, o + 0x00u, s->used);
    savesSetI32(p, o + 0x04u, s->carIdent);
    savesSetI32(p, o + 0x08u, s->roofDay);
    savesSetI32(p, o + 0x0Cu, s->roofNight);
    savesSetI32(p, o + 0x10u, s->roofRain);
    savesSetI32(p, o + 0x14u, s->windowsTint);
    savesSetI32(p, o + 0x18u, s->colourIndex);
    savesSetU32(p, o + 0x1Cu, s->colour0);
    savesSetU32(p, o + 0x20u, s->colour1);
    savesSetF32(p, o + 0x24u, s->odometerM);
    putName(p->data + o + 0x28u, s->registration);
    savesSetI32(p, o + 0x34u, s->transmission);
    savesSetI32(p, o + 0x38u, s->abs);
    return true;
}

int savesWindowsLevel(int32_t raw)
{
    return raw >= 0 && raw <= SAVES_WINDOWS_MAX ? (int)raw : SAVES_WINDOWS_DEFAULT;
}

int savesWindowsGrey(int level)
{
    static const int grey[SAVES_WINDOWS_MAX + 1] = {48, 80, 112, 144, 176};
    return grey[savesWindowsLevel(level)];
}

int savesGarageWindows(const SavesProfile *p, int slot)
{
    if (!p || slot < 0 || slot >= SAVES_GARAGE_SLOTS) return SAVES_WINDOWS_DEFAULT;
    if (!savesGetI32(p, SAVES_OFF_GARAGE + 0x40u * (size_t)slot)) return SAVES_WINDOWS_DEFAULT;
    return savesWindowsLevel(savesGetI32(p, SAVES_OFF_GARAGE_WINDOWS(slot)));
}

bool savesGarageSetWindows(SavesProfile *p, int slot, int level)
{
    if (!p || slot < 0 || slot >= SAVES_GARAGE_SLOTS) return false;
    if (!savesGetI32(p, SAVES_OFF_GARAGE + 0x40u * (size_t)slot)) return false;
    if (level < 0) level = 0;
    if (level > SAVES_WINDOWS_MAX) level = SAVES_WINDOWS_MAX;
    savesSetI32(p, SAVES_OFF_GARAGE_WINDOWS(slot), level);
    return true;
}

bool savesPastCarGet(const SavesProfile *p, int index, SavesPastCar *out)
{
    if (!p || !out || index < 0 || index >= SAVES_PAST_CARS) return false;
    size_t o = SAVES_OFF_PAST_CARS + 0x18u * (size_t)index;
    memset(out, 0, sizeof *out);
    out->carIdent = (int8_t)p->data[o];
    out->kudosGained = savesGetF32(p, o + 0x04u);
    memcpy(out->registration, p->data + o + 0x08u, SAVES_NAME_BYTES);
    out->registration[SAVES_NAME_BYTES] = 0;
    out->odometerM = savesGetF32(p, o + 0x14u);
    return true;
}

bool savesPastCarSet(SavesProfile *p, int index, const SavesPastCar *car)
{
    if (!p || !car || index < 0 || index >= SAVES_PAST_CARS) return false;
    size_t o = SAVES_OFF_PAST_CARS + 0x18u * (size_t)index;
    memset(p->data + o, 0, 0x18u);
    p->data[o] = (uint8_t)car->carIdent;
    savesSetF32(p, o + 0x04u, car->kudosGained);
    putName(p->data + o + 0x08u, car->registration);
    savesSetF32(p, o + 0x14u, car->odometerM);
    return true;
}

bool savesNameGet(const SavesProfile *p, int which, char out[SAVES_NAME_BYTES + 1])
{
    if (!p || !out || which < 0 || which > 2) return false;
    memcpy(out, p->data + NAME_OFF[which], SAVES_NAME_BYTES);
    out[SAVES_NAME_BYTES] = 0;
    return true;
}

bool savesNameSet(SavesProfile *p, int which, const char *name)
{
    if (!p || which < 0 || which > 2) return false;
    putName(p->data + NAME_OFF[which], name);
    return true;
}

/* 0x8c05c286: modes HOTLAP, TIMED RUN, ONE ON ONE, STREET RACE, CHALLENGE count. */
static bool counted(uint8_t mode) { return mode == 0 || mode == 1 || mode == 3 || mode == 5 || mode == 6; }

float savesKudosTotal(SavesProfile *p, const SavesWriteContext *c)
{
    if (!p) return 0.0f;
    volatile float total = 0.0f;
    int n = c ? c->raceCount : 0;
    if (n > SAVES_RACES) n = SAVES_RACES;
    for (int i = 0; i < n; i++) {
        if (!c->raceMode || !counted(c->raceMode[i])) continue;
        if (c->score) total = total + c->score(c->user, i, p->data + SAVES_OFF_RACES + 16u * (size_t)i);
    }
    total = total - savesKudosDiscarded(p);
    savesSetF32(p, SAVES_OFF_KUDOS, total);
    return total;
}

void savesRefreshSummary(SavesProfile *p, const SavesWriteContext *c)
{
    if (!p) return;
    float k = savesKudosTotal(p, c);
    savesSetF32(p, SAVES_OFF_SUMMARY_KUDOS, k);
    savesSetI32(p, SAVES_OFF_SUMMARY_CONST, 12);
    savesSetI32(p, SAVES_OFF_SUMMARY_CONST + 4, 18);
    savesSetI32(p, SAVES_OFF_SUMMARY_CONST + 8, 23);
    for (int i = 0; i < SAVES_GARAGE_SLOTS; i++) {
        size_t o = SAVES_OFF_GARAGE + 0x40u * (size_t)i;
        savesSetI32(p, SAVES_OFF_SUMMARY_GARAGE + 4u * (size_t)i, savesGetI32(p, o) ? savesGetI32(p, o + 4) : -1);
    }
    if (c) {
        const int raceBits = (SAVES_OFF_SUMMARY_GROUPBITS - SAVES_OFF_SUMMARY_RACEBITS) * 8;
        for (int i = 0; i < c->summaryRaceCount && i < raceBits; i++) {
            size_t byte = SAVES_OFF_SUMMARY_RACEBITS + (size_t)(i / 8);
            uint8_t bit = (uint8_t)(1u << (i % 8));
            p->data[byte] = (uint8_t)(p->data[byte] & (uint8_t)(0xff - bit));
            if (savesRaceFlags(p, c->summaryRaceFirst + i) & 1) p->data[byte] |= bit;
        }
    }
    for (int i = 0; i < SAVES_GROUPS; i++) {
        size_t byte = SAVES_OFF_SUMMARY_GROUPBITS + (size_t)(i / 8);
        uint8_t bit = (uint8_t)(1u << (i % 8));
        p->data[byte] = (uint8_t)(p->data[byte] & (uint8_t)(0xff - bit));
        if (savesGroupFlags(p, i)) p->data[byte] |= bit;
    }
    memcpy(p->data + SAVES_OFF_SUMMARY_FIRST, p->data + SAVES_OFF_FIRST_NAME, SAVES_NAME_BYTES);
    memcpy(p->data + SAVES_OFF_SUMMARY_NICK, p->data + SAVES_OFF_NICKNAME, SAVES_NAME_BYTES);
    memcpy(p->data + SAVES_OFF_SUMMARY_SECOND, p->data + SAVES_OFF_SECOND_NAME, SAVES_NAME_BYTES);
}

void savesPrepareWrite(SavesProfile *p, const SavesWriteContext *c)
{
    if (!p) return;
    savesSetU32(p, SAVES_OFF_VERSION, SAVES_DATA_VERSION);
    memcpy(p->data + SAVES_OFF_SUMMARY_NAME, "KATS SATO", 10);
    savesSetU32(p, SAVES_OFF_SIZE, SAVES_DATA_SIZE);
    if (c && c->stamp) memcpy(p->data + SAVES_OFF_STAMP, c->stamp, SAVES_STAMP_BYTES);
    savesRefreshSummary(p, c);
}
