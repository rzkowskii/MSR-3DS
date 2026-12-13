#ifndef MSR_KUDOS_SETUP_H
#define MSR_KUDOS_SETUP_H
#include "kudos.h"

/* D27 (qa/evidence/E37-chapter-byte-proof.md): the original stores the stage chapter as a
 * 0-based byte at stage +8 (CHAPTER01 -> 0 ... FINAL_CHAPTER -> 24, -1 = not a chapter race).
 * Every `chapter` argument of the kudos* and eventrules functions, KudosContext.chapter and
 * EventRulesContext.chapter is that stored byte. kudosChapterByte is the ONLY place where a
 * chapter given in another base is converted; no caller adds or subtracts 1 (gate:
 * tools/check_chapter_convention.py). */
typedef enum {
    KUDOS_CHAPTER_INDEX,    /* 0-based catalogue index (MenusEvent.chapter, EventSetup.chapter, MSRE +136): identity */
    KUDOS_CHAPTER_NUMBER    /* 1-based number the menus show and the .kudos word +20 holds: number - 1 */
} KudosChapterBase;
#define KUDOS_CHAPTER_NONE    (-1)  /* not a chapter race (stage +8 == 0xFF) */
#define KUDOS_CHAPTER_INVALID (-2)  /* out of range: every consumer rejects it */
/* The stored stage +8 byte for `chapter` given in `base`: 0..127, KUDOS_CHAPTER_NONE for an
 * index of -1, else KUDOS_CHAPTER_INVALID (a number below 1, a value above 127). */
int32_t kudosChapterByte(int32_t chapter, KudosChapterBase base);

/* Fresh executable initialization, HOTLAP kind 0. GENERALCAR times are
 * seconds from the owner's CARS.INI. This does not reinitialize an existing
 * retail session: 0x8c019bf2 replaces its own reference-time globals. */
bool kudosContextInit(KudosContext *context, int32_t targetMs, int32_t chapter,
                      int32_t chapterCount, float carScale,
                      float generalBaseSeconds, float generalFastSeconds);
/* Whole-second initial Timed Run limit, or 0 if the inputs cannot bind. */
int32_t kudosTimedRunDefaultMs(int32_t targetMs, int32_t chapter, float base, float fast);
/* Initial Hotlap target in 100 ms steps, or 0 if the inputs cannot bind. */
int32_t kudosHotlapDefaultMs(int32_t targetMs, int32_t chapter, float base, float fast);
#endif
