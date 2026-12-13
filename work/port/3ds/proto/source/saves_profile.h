#ifndef MSR_SAVES_PROFILE_H
#define MSR_SAVES_PROFILE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Single-player profile in the original MSRSINGL.SAV data-section layout
 * (RAM image 0x8c186044, 0x8404 bytes; qa/FRONTEND-SAVE.md 6.3, qa/SAVES.md).
 * The profile is kept as the raw little-endian image so bytes whose meaning is
 * not decoded (Time Attack lists, settings block, ghosts) survive a round trip.
 * All accessors are bounds-checked and endian-explicit. */

#define SAVES_DATA_SIZE      0x8404u
#define SAVES_DATA_VERSION   5u
#define SAVES_RACES          585   /* 0x249 */
#define SAVES_CHAPTERS       25
#define SAVES_GROUPS         50
#define SAVES_BONUSES        50
#define SAVES_GARAGE_SLOTS   6
#define SAVES_PAST_CARS      6
#define SAVES_NAME_BYTES     12
#define SAVES_NO_TIME_MS     36000000
#define SAVES_STAMP_BYTES    24    /* copied from RAM 0x8c4b1b28 by the writer */

/* Data-section offsets (offset = RAM - 0x8c186044). */
enum {
    SAVES_OFF_SIZE = 0x000, SAVES_OFF_VERSION = 0x004, SAVES_OFF_SUMMARY_NAME = 0x008,
    SAVES_OFF_SUMMARY_FIRST = 0x028, SAVES_OFF_SUMMARY_SECOND = 0x034, SAVES_OFF_SUMMARY_NICK = 0x040,
    SAVES_OFF_SUMMARY_GARAGE = 0x04C, SAVES_OFF_SUMMARY_RACEBITS = 0x064, SAVES_OFF_SUMMARY_GROUPBITS = 0x085,
    SAVES_OFF_SUMMARY_KUDOS = 0x08C, SAVES_OFF_SUMMARY_CONST = 0x090,
    SAVES_OFF_HIGHEST_CHAPTER = 0x0A0, SAVES_OFF_KUDOS = 0x0A4, SAVES_OFF_KUDOS_DISCARDED = 0x0A8,
    SAVES_OFF_HIRED_CAR = 0x0BC, SAVES_OFF_CURRENT_RACE = 0x0C0, SAVES_OFF_CURRENT_CIRCUIT = 0x0C4,
    SAVES_OFF_CURRENT_MODE = 0x0DC,
    SAVES_OFF_JOKERS = 0x0E4, SAVES_OFF_NEXT_JOKER = 0x0E8,
    /* transient "what just happened" flags written by 0x8c0194ac (inside the saved range) */
    SAVES_OFF_AWARD_CAR = 0x1E4, SAVES_OFF_CAR_EARNED = 0x1E8, SAVES_OFF_CHAPTER_REACHED_INDEX = 0x1EC,
    SAVES_OFF_CHAPTER_REACHED = 0x1F0, SAVES_OFF_LAST_RACE_UNLOCKED = 0x1F4, SAVES_OFF_RACES_UNLOCKED = 0x1F8,
    SAVES_OFF_FINAL_CHAPTER = 0x204, SAVES_OFF_JOKERS_GAINED = 0x208, SAVES_OFF_JOKER_GAINED = 0x20C,
    SAVES_OFF_CURRENT_CHAPTER = 0x3B0, SAVES_OFF_FIRST_NAME = 0x3B7, SAVES_OFF_SECOND_NAME = 0x3C3,
    SAVES_OFF_NICKNAME = 0x3CF, SAVES_OFF_CURRENT_SLOT = 0x3E0, SAVES_OFF_GARAGE_SLOTS = 0x3E4,
    SAVES_OFF_LAST_CAMERA = 0x3E8, SAVES_OFF_DEFAULT_CAMERA = 0x3EC, SAVES_OFF_GARAGE = 0x3F0,
    SAVES_OFF_LAST_PLATE = 0x570, SAVES_OFF_CARS_EARNED = 0x57C,
    SAVES_OFF_BONUSES_EARNED = 0x588, SAVES_OFF_DISTANCE = 0x594, SAVES_OFF_JOKERS_PLAYED = 0x598,
    SAVES_OFF_STAMP = 0x5B4, SAVES_OFF_CHAPTER_FLAGS = 0x5CC,
    SAVES_OFF_RACES = 0x694, SAVES_OFF_GROUP_FLAGS = 0x2B24, SAVES_OFF_BONUS_STATE = 0x2BEC,
    SAVES_OFF_PAST_CARS = 0x2CB4,
    SAVES_OFF_QUICK_RACE_LAPS = 0x2F18, SAVES_OFF_QUICK_RACE_WEATHER = 0x2F40,
    SAVES_OFF_QUICK_OPP_CAR = 0x2F6C, SAVES_OFF_QUICK_OPP_COLOUR = 0x2F80,
    SAVES_OFF_QUICK_RACE_TIME = 0x3310,
    SAVES_OFF_CHAPTER_CURSOR = 0x5D0,   /* + 8 * chapter: race selected within the chapter */
    SAVES_OFF_ATTACK_SPLITS = 0x3340, SAVES_OFF_DRIVER_NAMES = 0x3FE8,
    SAVES_OFF_ATTACK_SECONDARY = 0x5F74
};

typedef struct { uint8_t data[SAVES_DATA_SIZE]; } SavesProfile;

/* Race record, 16 bytes at 0x694 + 16*race (same bytes eventrules/kudos_record use). */
typedef struct {
    uint8_t flags;      /* 1 available, 2 attempted, 4 completed, 8 target met, 0x10 Joker, 0x80 cheat */
    uint8_t driver;     /* garage slot | 0x80, or hired car */
    int16_t target100;  /* +2 */
    int32_t value4;     /* +4 best time ms (36000000 = none) / mode value */
    uint16_t style;     /* +8: bits 0..9 styleTen, 10..15 styleSix */
    uint8_t penaltyA, penaltyB; /* +10, +11 */
    uint32_t extra;     /* +12, not decoded */
} SavesRaceRecord;

/* Garage slot, 0x40 bytes at 0x3f0 + 0x40*slot (qa/evidence/E22-garage-timezone-multicircuit.md).
 * First three fields keep the positional-init order {used, carIdent, registration}. */
typedef struct {
    int32_t used;                            /* +0x00: 0 empty, 1 occupied */
    int32_t carIdent;                        /* +0x04: car table index */
    char registration[SAVES_NAME_BYTES + 1]; /* +0x28..+0x33: 12 raw bytes, NUL-terminated */
    int32_t roofDay, roofNight, roofRain;    /* +0x08/+0x0c/+0x10: 0 topless, 1 hardtop, 2 softtop */
    int32_t windowsTint;                     /* +0x14: 0..4, default 2 */
    int32_t colourIndex;                     /* +0x18 */
    uint32_t colour0, colour1;               /* +0x1c/+0x20 */
    float odometerM;                         /* +0x24: metres */
    int32_t transmission;                    /* +0x34: 0 manual, 1 automatic */
    int32_t abs;                             /* +0x38: 0 off, 1 on */
} SavesGarageSlot;

/* Past-car history entry, 0x18 bytes at 0x2cb4 + 0x18*i (qa/evidence/E22). */
typedef struct {
    int8_t carIdent;                         /* +0x00: -1 empty */
    float kudosGained;                       /* +0x04 */
    char registration[SAVES_NAME_BYTES + 1]; /* +0x08..+0x13: 12 raw bytes, NUL-terminated */
    float odometerM;                         /* +0x14 */
} SavesPastCar;

/* Little-endian field helpers (offset-checked; out-of-range reads return 0). */
uint32_t savesGetU32(const SavesProfile *p, size_t off);
void savesSetU32(SavesProfile *p, size_t off, uint32_t v);
int32_t savesGetI32(const SavesProfile *p, size_t off);
void savesSetI32(SavesProfile *p, size_t off, int32_t v);
float savesGetF32(const SavesProfile *p, size_t off);
void savesSetF32(SavesProfile *p, size_t off, float v);

/* New profile: zeroed image, size/version stamped, names from FRONTEND.INI
 * [GAME VARS] defaults ("Kats" "Sato" "Okama"), every best time 36000000,
 * hired car / current slot -1. Unknown #4 in FRONTEND-SAVE.md: the original
 * new-game initialiser was not located, so the remaining defaults are INFERRED. (queue: none yet, see T7.md) */
void savesProfileNew(SavesProfile *p, const char *first, const char *second, const char *nick);

/* Reader acceptance as 0x8c0b3af4: exactly 0x8404 bytes, [0]==0x8404, [1]==5. */
bool savesProfileValid(const uint8_t *data, size_t len);
bool savesProfileFromBytes(SavesProfile *p, const uint8_t *data, size_t len);

float savesKudos(const SavesProfile *p);
float savesKudosDiscarded(const SavesProfile *p);
int32_t savesJokers(const SavesProfile *p);
float savesNextJoker(const SavesProfile *p);
int32_t savesHighestChapter(const SavesProfile *p);

bool savesRaceGet(const SavesProfile *p, int race, SavesRaceRecord *out);
bool savesRaceSet(SavesProfile *p, int race, const SavesRaceRecord *r);
uint8_t savesRaceFlags(const SavesProfile *p, int race);
bool savesDriverNameGet(const SavesProfile *p, int race, char out[SAVES_NAME_BYTES + 1]);
bool savesDriverNameSet(SavesProfile *p, int race, const char *name);

/* The caller must bind an eligible appended race and its split row through the owner catalog.
 * Timing is [lap, cumulative split 2, cumulative split 1] in milliseconds. */
int32_t savesTimeAttackBest(const SavesProfile *p, int race);
void savesTimeAttackDetails(const SavesProfile *p, int race, int split,
                            char driver[SAVES_NAME_BYTES + 1], int32_t splits[2]);
bool savesTimeAttackImprove(SavesProfile *p, int race, int split, const int32_t times[3],
                            uint8_t driver);
uint32_t savesChapterFlag(const SavesProfile *p, int chapter);
uint32_t savesGroupFlags(const SavesProfile *p, int group);
uint32_t savesBonusState(const SavesProfile *p, int bonus);

bool savesGarageGet(const SavesProfile *p, int slot, SavesGarageSlot *out);
bool savesGarageSet(SavesProfile *p, int slot, const SavesGarageSlot *s);

/* WINDOWS setting (window tint) of a garage car: int32 at record +0x14, i.e. image offset
 * 0x404 + 0x40*slot (qa/evidence/E74-windows-setting.md). Levels 0..4 = Fully light .. Fully dark;
 * the original editor only ever stores 0..4 and its renderer indexes the grey table raw. */
#define SAVES_WINDOWS_MAX      4
#define SAVES_WINDOWS_DEFAULT  2    /* editor entry 0x8c0524f8 sets 2 ("Medium") */
#define SAVES_OFF_GARAGE_WINDOWS(slot) (SAVES_OFF_GARAGE + 0x40u * (size_t)(slot) + 0x14u)
/* Level to use for a raw stored word. Port decision, no original code: a word outside 0..4 (corrupt
 * or foreign) reads as the default instead of indexing past the table. */
int savesWindowsLevel(int32_t raw);
/* Grey level 0..255 the glass is drawn with: table 0x8c112144 = {48,80,112,144,176}. Out-of-range
 * levels are treated as savesWindowsLevel() does. */
int savesWindowsGrey(int level);
/* Level of an OWNED garage car; default (2) for an empty or invalid slot (the original never reads
 * an unused record). Pure read: never writes the profile. */
int savesGarageWindows(const SavesProfile *p, int slot);
/* Sets the level of an OWNED car, clamped to 0..4. Touches only the 4 bytes at +0x14. Returns false
 * (nothing written) for an invalid or empty slot. */
bool savesGarageSetWindows(SavesProfile *p, int slot, int level);
bool savesPastCarGet(const SavesProfile *p, int index, SavesPastCar *out);
bool savesPastCarSet(SavesProfile *p, int index, const SavesPastCar *car);
/* Names: 12 raw bytes each, unaligned (0x3b7/0x3c3/0x3cf); which: 0 first, 1 second, 2 nick. */
bool savesNameGet(const SavesProfile *p, int which, char out[SAVES_NAME_BYTES + 1]);
bool savesNameSet(SavesProfile *p, int which, const char *name);

/* Per-race score used by the Kudos total (0x8c05c270 -> 0x8c05c13c). The
 * caller supplies it (normally eventRulesScore().total); `record` is the raw
 * 16-byte record. Only races whose static mode is 0,1,3,5,6 are summed
 * (0x8c05c286). */
typedef float (*SavesRaceScoreFn)(void *user, int race, const uint8_t record[16]);

typedef struct {
    int raceCount;                 /* 0x8c1a2ad4 */
    const uint8_t *raceMode;       /* static race +4 per race */
    SavesRaceScoreFn score;        /* NULL: every race scores 0 */
    void *user;
    int summaryRaceFirst;          /* 0x8c1a299c: first race of the summary bit array */
    int summaryRaceCount;          /* 0x8c1a2ac4 */
    const uint8_t *stamp;          /* SAVES_STAMP_BYTES from 0x8c4b1b28, NULL keeps the bytes */
} SavesWriteContext;

/* 0x8c05c2ba: total = sum(score) - discarded, stored at +0xa4 and returned. */
float savesKudosTotal(SavesProfile *p, const SavesWriteContext *c);

/* Exactly what the single-player branch of the writer 0x8c06f142 does to the
 * RAM image before handing it to the BUP library: [1]=5, strcpy(+8,"KATS SATO"),
 * [0]=0x8404, copy the 24-byte stamp to +0x5b4, then the VMU-browser summary
 * refresh 0x8c019f82 (Kudos total, constants 12/18/23, garage ids, race and
 * group bit arrays, name copies). */
void savesPrepareWrite(SavesProfile *p, const SavesWriteContext *c);
void savesRefreshSummary(SavesProfile *p, const SavesWriteContext *c);   /* 0x8c019f82 only */

#endif
