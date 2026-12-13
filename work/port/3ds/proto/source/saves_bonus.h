#ifndef MSR_SAVES_BONUS_H
#define MSR_SAVES_BONUS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "saves_profile.h"
#include "menus_pack.h"   /* struct layout only: saves_bonus.c calls nothing in menus_pack.c */

/* Item 4.5: OPEN CIRCUITS, [BONUS] rewards, Joker INI binding, new-profile
 * Joker defaults and the record tables. Every function mirrors one original
 * routine (MSR.BIN, addresses below); lanes/4.5/README.md has the decode.
 *
 *   0x8c016708  [BONUS] section start: count++, record +2 = -1
 *   0x8c01790e  [BONUS] keys: Name +4, Reward +8, Chapter +0x10 (s8), Race +3 (u8),
 *               Kudos +0x14 (f32), Restrict: car group name -> +2 = car index,
 *               otherwise sscanf("%d-%d", start, end): +1 = start/10, +0 = end/10
 *   0x8c0179ea  [OPEN CIRCUITS] Circuit = name -> 0x8c1a2948[count++]
 *               (more than 10: a debug message about too many circuits opened)
 *   0x8c018126  [GAME VARS] JokersEvery f32 0x8c1ac31c, InitialJokers i32 0x8c1ac314,
 *               MaxJokers i32 0x8c1ac318
 *   0x8c018eda  new profile: +0xe4 = InitialJokers, +0xe8 = JokersEvery
 *   0x8c01939c  OPEN CIRCUITS pass (called from 0x8c0194ac at 0x8c0195c0 and 0x8c018ac8)
 *   0x8c013ab4  bonus lookup by (chapter, race)
 *   0x8c013afe  bonus condition bits
 *   0x8c0c37d8  bonus evaluation inside the results routine 0x8c0c35dc
 *   0x8c0c3970  bonus reward grant
 *   0x8c06c4e0  per-race best record replacement
 *   0x8c06c428  per-chapter and overall Kudos records
 */

#define SAVES_BONUS_TEXT 32
#define SAVES_OPEN_CIRCUITS 10   /* array 0x8c1a2948..0x8c1a2970 */

/* Bonus record (0x18 bytes at 0x8c1a248c + 0x18*i). */
typedef struct {
    uint8_t timeEnd10;          /* +0 */
    uint8_t timeStart10;        /* +1 */
    int8_t car;                 /* +2: car index, -1 = any */
    uint8_t race1;              /* +3: race within chapter, 1-based */
    char name[SAVES_BONUS_TEXT];   /* +4 (pointer in the original) */
    char reward[SAVES_BONUS_TEXT]; /* +8 (pointer in the original) */
    int8_t chapter1;            /* +0x10: 1-based */
    float kudos;                /* +0x14 */
} SavesBonus;

typedef struct {
    int bonusCount;                             /* 0x8c1a2ad0 */
    SavesBonus bonus[SAVES_BONUSES];
    int openCount;                              /* 0x8c1a2ae0 */
    char open[SAVES_OPEN_CIRCUITS][SAVES_BONUS_TEXT];
    bool openOverflow;                          /* the original's error message */
    bool bonusOverflow;
    int32_t initialJokers;                      /* 0x8c1ac314 */
    int32_t maxJokers;                          /* 0x8c1ac318 */
    float jokersEvery;                          /* 0x8c1ac31c */
} SavesExtras;

/* Restrict = <name>: 0x8c013de4 (is it a car group name?) then 0x8c013d70 (car index
 * whose +8 or +0xc name matches, 0 when none). Return -2 if `name` is not a group,
 * otherwise the car index. NULL resolver: every Restrict is parsed as a time range. */
typedef int (*SavesCarResolver)(void *user, const char *name);

/* Boot defaults before EXTRAS.INI loads (0x8c014270, qa/evidence/E23-jokers.md):
 * InitialJokers 3, MaxJokers 5, JokersEvery 500.0f. Retail EXTRAS.INI overrides
 * InitialJokers = 0 and JokersEvery = 1000. */
void savesExtrasInit(SavesExtras *x);
bool savesExtrasAddIni(SavesExtras *x, const char *text, size_t len, SavesCarResolver car, void *user);

/* 0x8c018eda: Joker fields of a new profile. */
void savesProfileApplyJokerDefaults(SavesProfile *p, const SavesExtras *x);

/* ---------------------------------------------------------------- OPEN CIRCUITS */
typedef struct {
    const SavesExtras *extras;
    bool multiplayer;               /* P+0x2ee0 (0x8c188f24) */
    int raceFirst, raceCount;       /* 0x8c1a299c / 0x8c1a29a0: time-attack circuit races */
    const char *const *raceCircuit; /* circuit name of each global race (static +0x24 -> name) */
    int raceCircuitCount;
    const char *const *routeNames;  /* 0x8c198ef0 + 0x14*i */
    int routeCount;                 /* 0x8c1a2ac4 */
    uint8_t *mpRouteOpen;           /* 0x8c18ec82 [routeCount], may be NULL */
} SavesOpenContext;

/* Set availability on an empty race flag byte. */
bool savesOpenCircuit(SavesProfile *p, int race);
/* 0x8c01939c. Single player: the first four Circuit names open (flag |= 1) every
 * time-attack race whose circuit matches, if the race flag byte is still 0.
 * Multiplayer: every Circuit name sets mpRouteOpen[route] = 1. */
void savesOpenCircuits(SavesProfile *p, const SavesOpenContext *c);

/* ---------------------------------------------------------------- BONUS */
/* 0x8c013ab4: first bonus with chapter1 == chapter+1 and race1 == race+1, else -1. */
int savesBonusFind(const SavesExtras *x, int chapter, int race);

/* 0x8c013afe. bit0: car restriction met (car == -1 or car == garage[current slot].carIdent,
 * -1 when no slot); bit1: time restriction met. `hour` is the route's local time of day
 * (0x8c07d6b0 on the route's timezone). Index -1 returns 0. */
unsigned savesBonusCondition(const SavesExtras *x, int index, const SavesProfile *p, float hour);
/* The same with the driven car's table index supplied by the caller (-1 none). */
unsigned savesBonusConditionFor(const SavesBonus *b, int32_t carIdent, float hour);

/* 0x8c0c29e0, run by the results routine 0x8c0c35dc for every attempt: for each circuit of the raced
 * event, the first Time Attack race (static mode 2) on that circuit becomes available when its flag
 * byte is 0 or has 0x80 (0x80 is cleared). */
void savesOpenTimeAttack(SavesProfile *p, const uint8_t *raceMode, const char *const *raceCircuit,
                         int raceCount, const char *const *circuits, int circuitCount);

typedef struct {
    const char *const *carAltName;  /* car +0xc, the CARS.INI Style key (0x8c191c54 + 0x1bc*i) */
    const char *const *carGroup;    /* car +0x10 */
    int carCount;                   /* 0x8c1a2ab4 */
    const char *const *groupName;   /* group +0 (0x8c1a216c + 0x10*g) */
    const int32_t *groupFirstCar;   /* group +8 */
    int groupCount;                 /* 0x8c1a2adc */
    const char *const *cheatName;   /* 0x8c53aa58 + 0x14*i */
    int cheatCount;                 /* 0x8c1134fc */
    const char *const *routeNames;  /* as SavesOpenContext */
    int routeCount;
    int raceFirst;                  /* 0x8c1a299c */
} SavesBonusRewardContext;

typedef enum { SAVES_REWARD_NONE, SAVES_REWARD_CAR, SAVES_REWARD_JOKERS, SAVES_REWARD_GARAGE,
               SAVES_REWARD_CHEAT, SAVES_REWARD_CIRCUIT } SavesRewardKind;

/* 0x8c0c3970. Car: group(car) flags |= 1, award car = group first car, car-earned flag.
 * JOKERS: +3 Jokers, +3 Jokers gained, Joker-gained flag. GARAGE_SLOT: slots < 6 -> +1.
 * Cheat name: byte 0x32a8+i = 1, +0x258 = 1. Route name: race(raceFirst + route) |= 1.
 * Returns what was granted (NONE = "Cannot find bonus"). */
SavesRewardKind savesBonusGrant(SavesProfile *p, const SavesBonusRewardContext *c, const SavesBonus *b);

/* 0x8c0c37d8..0x8c0c3862 (only when the profile's current mode +0xdc == 8): bonus for
 * (current chapter +0x3b0, current race in chapter +0x5d0+8*ch); needs condition bits 3 and
 * state bit0; clears bit0; unless already earned (bit3) sets +0x24c, then if raceScore >= kudos
 * sets bit3, +0x250, +0x588++ and grants. Returns the bonus index acted on, or -1. */
int savesBonusEvaluate(SavesProfile *p, const SavesExtras *x, const SavesBonusRewardContext *c,
                       float raceScore, float hour, SavesRewardKind *granted);

/* 0x8c05f89a: first cheat whose name matches exactly gets byte 0x32a8+i = 1. Returns i, or -1. */
int savesCheatUnlock(SavesProfile *p, const char *const *cheatName, int cheatCount, const char *name);

/* The bonus part of the race start 0x8c01b68e: the bonus of (current chapter +0x3b0, race in
 * chapter +0x5d0+8*ch), unless already earned (bit3), gets state = (state | 1) & 0xfb. Call at every
 * race start; savesBonusEvaluate needs that bit0. Returns the bonus index armed, or -1. */
int savesBonusRaceStart(SavesProfile *p, const SavesExtras *x);

/* 0x8c07d6b0: route local time as HH.MMSS (10.3 = 10:30), the unit of the Restrict windows.
 * hour/minute/second: console clock (0x8c4b1b28..30, filled by 0x8c02d210 from the RTC).
 * cityGmt: LOCATIONS.INI [CITY] GMT of the route's area; homeGmt: the player's time zone (0x8c1a4110).
 * haveZone false is the original's r4 < 0 path (no zone shift). */
float savesLocalHour(int hour, int minute, int second, bool haveZone, int cityGmt, int homeGmt);

/* ---------------------------------------------------------------- frontend pack */
/* Name tables for the two contexts, filled from the pack. Strings point into the pack. */
typedef struct {
    const char *raceCircuit[SAVES_RACES];
    uint8_t raceMode[SAVES_RACES];  /* 2 where raceCircuit is a Time Attack race, else 0 */
    const char *routeNames[MENUS_MAX_CIRCUITS];
    const char *carStyle[CAR_LIST_MAX], *carGroup[CAR_LIST_MAX];
    const char *groupName[CAR_GROUP_MAX];
    int32_t groupFirstCar[CAR_GROUP_MAX];
    const char *cheatName[MENUS_MAX_CHEATS];
} SavesPackTables;

/* savesExtrasInit, then the B / O rows and the Joker V rows. False (extras left at the boot
 * defaults plus Jokers) when the pack predates those rows. */
bool savesExtrasFromPack(SavesExtras *x, const MenusPack *pack);
/* Fill `t` and either context (each may be NULL). The contexts point into `t`, `x` and `pack`.
 * raceFirst = event count, raceCount = route count (0x8c1a299c / 0x8c1a29a0). False when the pack
 * lacks the route (A) rows, car Style fields or cheat (H) rows. */
bool savesPackContexts(SavesPackTables *t, const MenusPack *pack, const SavesExtras *x,
                       SavesOpenContext *open, SavesBonusRewardContext *reward);
/* City GMT of a circuit (A row), and the original's default home zone (V HomeTimeZone). */
bool savesPackCircuitGmt(const MenusPack *pack, const char *circuit, int *gmt);
bool savesPackHomeGmt(const MenusPack *pack, int *gmt);

/* ---------------------------------------------------------------- records */
#define SAVES_OFF_BEST_RECORDS   0x5F74   /* 585 x 16 bytes, to the end of the image */
#define SAVES_OFF_CHAPTER_RECORDS 0x5B54  /* 25 x {f32 kudos, char name[12]} */
#define SAVES_OFF_KUDOS_RECORD   0x5CE4   /* f32 + char name[12] */
#define SAVES_OFF_RECORD_SET     0x1E0
#define SAVES_OFF_MP_SLOT        0x2EE8   /* garage slot index compared with the driver byte */
#define SAVES_OFF_CHEATS_ON      0x32A8   /* 0x8c1892ec: one byte per cheat, set by 0x8c05f89a */

/* 0x8c06c4e0. Mode 2 or 8: nothing. If the best record was attempted (flags & 2) and its
 * score is higher than the new one, keep it. Otherwise +0x1e0 = 1, copy the 16-byte race
 * record to the best record, nickname -> driver name (12 bytes at 0x3fe8 + 12*race), and
 * a driver byte equal to (P[0x2ee8] | 0x80) becomes the low byte of garage[P[0x2ee8]].carIdent.
 * Returns true when replaced. */
bool savesRecordReplace(SavesProfile *p, int race, uint8_t mode, SavesRaceScoreFn score, void *user);

/* 0x8c06c428. For each chapter: keep the stored record unless it is non-zero and greater
 * than the new chapter score (equal replaces). Same rule for the overall Kudos record. */
typedef float (*SavesChapterScoreFn)(void *user, int chapter);
void savesChapterRecords(SavesProfile *p, int chapterCount, SavesChapterScoreFn score, void *user,
                         float kudosTotal);

/* ---------------------------------------------------------------- garage discard & Jokers */
/* 0x8c05c37c: sum of counted race scores whose driver byte is (slot | 0x80). */
float savesGarageSlotKudos(const SavesProfile *p, int slot, int raceCount,
                           const uint8_t *raceMode, SavesRaceScoreFn score, void *user);
/* 0x8c05c3d2: max(0, slotKudos) * (0.05f * carScale), or 0 when slot unused (E22). */
float savesGarageDiscardLoss(const SavesProfile *p, int slot, float carScale, int raceCount,
                             const uint8_t *raceMode, SavesRaceScoreFn score, void *user);
/* 0x8c06c5cc + 0x8c0558a8: add loss to P+0xa8, rewrite driver == (slot|0x80) to carIdent
 * in both P+0x694 and P+0x5f74, push past_cars[0], set current_slot = -1, clear slot.used. */
bool savesGarageDiscard(SavesProfile *p, int slot, float carScale, int raceCount,
                        const uint8_t *raceMode, SavesRaceScoreFn score, void *user,
                        float *lossOut);
/* 0x8c056f8c: true when car Style begins with "CHEAT" (disables Street Racing). */
bool savesCarIsCheat(const char *style);
/* 0x8c01b7a0..0x8c01b866 (E23): clear bit 0x10 on round 0; if armed, decrement P+0xe4
 * and increment P+0x598 when !isRestart, and set bit 0x10. Returns whether bit 0x10 is set. */
bool savesJokerConsume(SavesProfile *p, int race, int roundIndex, bool armed, bool isRestart);

#endif
