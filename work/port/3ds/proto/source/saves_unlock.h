#ifndef MSR_SAVES_UNLOCK_H
#define MSR_SAVES_UNLOCK_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "saves_profile.h"
#include "saves_bonus.h"

/* Unlock derivation: CHAPTERnn.INI Kudos thresholds (loader 0x8c014270,
 * threshold arithmetic 0x8c017b0e..0x8c017bd0) and the unlock pass
 * 0x8c0194ac. See qa/SAVES.md. */

#define SAVES_MAX_RACES 0x249

typedef struct {
    int32_t firstRace, raceCount;   /* chapter record +8, +0xc (0x8c1a1f78 + 0x14*i) */
    float cumBase;                  /* +4: BaseKudos + previous chapter's cumBase */
    float aiScale;                  /* +0x10 */
    float kudos[64];                /* Kudos lines in file order */
    int kudosCount;
} SavesChapter;

typedef struct {
    int chapterCount, raceCount;
    SavesChapter chapters[SAVES_CHAPTERS];
    uint8_t raceMode[SAVES_MAX_RACES];      /* static race +4 */
    int8_t raceChapter[SAVES_MAX_RACES];    /* static race +8 */
    float raceThreshold[SAVES_MAX_RACES];   /* static race +0xc */
    bool raceHasThreshold[SAVES_MAX_RACES];
} SavesChapterTable;

/* 'Pak\x1b' LZ decoder (0x8c097000/0x8c097054). Returns decoded length, 0 on error. */
size_t savesUnpak(const uint8_t *in, size_t inLen, uint8_t *out, size_t cap);

void savesChaptersInit(SavesChapterTable *t);
/* Feed decoded INI files in the original load order (CHAPTER01..24, FINAL_CHAPTER;
 * CHAPTER25.INI is never opened). Race sections (HOTLAP, TIMED RUN, TIMEATTACK,
 * ONE ON ONE, HEAD TO HEAD, STREET RACE, CHALLENGE, CHAMPIONSHIP, CAR CHALLENGE)
 * become consecutive global race indices; the i-th Kudos= line of a [CHAPTER]
 * gives the threshold of its i-th race. chapterFile=false for files whose races
 * are not chapter races (EXTRAS, CAR_CHALLENGES): they get no threshold. */
bool savesChaptersAddIni(SavesChapterTable *t, const char *text, size_t len, bool chapterFile);

typedef struct {
    int32_t carCount, firstCar;     /* group record +4, +8 (0x8c1a216c, stride 0x10) */
    int8_t chapter;                 /* +0xc: Style = CHAPTER_n -> n-1, otherwise not a chapter group */
} SavesCarGroup;

typedef struct {
    const SavesChapterTable *table;
    int groupCount;                 /* 0x8c1a2adc */
    const SavesCarGroup *groups;
    const int32_t *carChallengeRace;/* 0x8c013e98 result per car index (NULL: skip that step) */
    int carCount;
    bool cheat;                     /* 0x8c1ac1f4 */
    int32_t jokerMax;               /* 0x8c1ac318 (boot 5) */
    float jokerEvery;               /* 0x8c1ac31c (boot 500, EXTRAS.INI JokersEvery) */
    const SavesOpenContext *open;   /* FUN_8c01939c data; NULL skips OPEN CIRCUITS */
    bool (*completionVerified)(void *user, int race); /* optional provenance for new chapter-group awards */
    void *completionUser;
} SavesUnlockContext;

#define SAVES_CHEAT_KUDOS 10000000.0f   /* 0x4b189680 */

/* Mirror of 0x8c0194ac(kudos), including FUN_8c01939c (OPEN CIRCUITS, call at
 * 0x8c0195c0) when c->open is set. Writes race flags, group flags, chapter
 * flags, Jokers and the transient result flags of the profile. */
void savesApplyUnlocks(SavesProfile *p, const SavesUnlockContext *c, float kudos);
/* The new-profile FREE groups and their Car Challenge entries. */
void savesOpenFreeCarGroups(SavesProfile *p, const SavesUnlockContext *c);
/* The car and Car Challenge steps, also used when a matched legacy profile first gains slot metadata. */
void savesApplyChapterCarUnlocks(SavesProfile *p, const SavesUnlockContext *c);

/* New-game init 0x8c018ce8 (group loop after its FUN_8c019afc call, before its call of 0x8c0194ac): every
 * car group whose chapter byte (group +0xc) is -1, i.e. Style FREE_*, gets flag |= 1. 0x8c0194ac itself never
 * sets those groups (its group loop matches chapter >= 0 only), so without this their CAR CHALLENGE races
 * stay closed. Also opens the CAR CHALLENGE race of each car of a newly flagged group (step 5 of 0x8c0194ac),
 * so a save made before this existed is repaired on load. Idempotent. Returns the number of groups flagged. */
int savesOpenFreeGroups(SavesProfile *p, const SavesUnlockContext *c);

/* The argument 0x8c0c35dc passes to 0x8c0194ac after a passed race (0x8c0c38a2..0x8c0c3946):
 * ((total - min0(event)) - min0(style)) - min0(penalty), in that order, single precision.
 * total = 0x8c05c2ba; the three parts are this race's 0x8c05bf30 / bfec / c066. */
float savesUnlockPassTotal(float total, float event, float style, float penalty);

/* 0x8c013c16: available, completed and target met. */
bool savesRaceComplete(const SavesProfile *p, int race);

#endif
