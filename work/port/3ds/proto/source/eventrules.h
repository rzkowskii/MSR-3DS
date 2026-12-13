#ifndef MSR_EVENTRULES_H
#define MSR_EVENTRULES_H
#include <stdbool.h>
#include <stdint.h>

/* Event-kind record scoring (original 0x8c05c13c and its per-kind helpers).
 * See qa/EVENT-RULES.md. Every value the original reads from global tables
 * (car Scale, opponent cars, circuit laps, Kudos constants) is an explicit
 * input here: the caller resolves opponents and cars first. */

typedef enum {
    EVENT_HOTLAP=0, EVENT_TIMED_RUN=1, EVENT_TIME_ATTACK=2, EVENT_ONE_ON_ONE=3,
    EVENT_HEAD_TO_HEAD=4, EVENT_STREET_RACE=5, EVENT_CHALLENGE=6,
    EVENT_CHAMPIONSHIP=7, EVENT_CAR_CHALLENGE=8
} EventMode;

typedef enum { HOTLAP_FASTEST=0, HOTLAP_AVERAGE=1 } HotlapType;

/* CHALLENGE Type (static race +7), from the 11-entry name table built at
 * 0x8c0151f2 and matched by the CHALLENGE Type parser loop. */
typedef enum {
    CHALLENGE_NONE=0, CHALLENGE_CONE=1, CHALLENGE_DISTANCE=2, CHALLENGE_STOPZONE=3,
    CHALLENGE_STOPZONE_CONES=4, CHALLENGE_TOPSPEED=5, CHALLENGE_TOPSPLITSPEED=6,
    CHALLENGE_AVERAGESPLITSPEED=7, CHALLENGE_MINSPEED=8, CHALLENGE_OVERTAKE=9,
    CHALLENGE_LAP=10
} ChallengeType;

#define EVENTRULES_MAX_OPPONENTS 32
#define EVENTRULES_MAX_CIRCUITS 16

typedef struct {
    uint8_t mode;            /* static race +4 */
    uint8_t subtype;         /* +7: HOTLAP Type or CHALLENGE Type */
    uint8_t opponentCount;   /* +5 */
    uint8_t circuitCount;    /* +6 */
    int32_t chapter;         /* +8 stored stage byte: 0-based, Chapter 1 = 0 ... FINAL_CHAPTER = 24 (kudos_setup.h), -1 = not a chapter race */
    int32_t slowMs, targetMs;/* +0x14, +0x18 */
    int32_t circuitLaps[EVENTRULES_MAX_CIRCUITS];     /* +0x24[i] (0x14 stride) +4 */
    float opponentScale[EVENTRULES_MAX_OPPONENTS];    /* car Scale of each +0x20[i] opponent */
    float playerScale;       /* car Scale of the record's driver/car */
    int32_t chapterCount;    /* 0x8c1a2ad8 */
    float timeAdjustment, chapterAdjustment;  /* 0x8c109fb0, 0x8c109fac */
    int32_t pointsPerCircuit;/* 0x8c1176bc (retail initial value 10); STREET RACE, circuits>1 */
    float challengeParam;    /* static race +0x1c: CHALLENGE Speed (5,6,7) or Overtake (9);
                              * OVERTAKE MaxOvertake is +0x18, i.e. targetMs read as an int */
} EventRulesContext;

#define EVENT_RULES_TARGET_MET 8u

/* Per-race profile record (0x10 bytes at 0x8c1866d8 + 16*race). */
typedef struct {
    uint8_t flags;           /* +0: 2 attempted, 4 completed, 8 target met, 0x10 Joker */
    int16_t field2;          /* +2: HOTLAP/TIMED RUN target/100; ONE ON ONE margin; STREET RACE requested value */
    int32_t value4;          /* +4: HOTLAP time; TIMED RUN time left; STREET RACE position/points */
    uint16_t styleTenBits;   /* +8 bits 0..9 */
    uint8_t styleSixBits;    /* +8 bits 10..15 */
    uint8_t penaltyA, penaltyB; /* +10, +11 */
} EventRulesRecord;

typedef enum { EVENTRULES_UNATTEMPTED, EVENTRULES_ABORTED, EVENTRULES_FAILED,
               EVENTRULES_PASSED, EVENTRULES_UNSCORED } EventRulesOutcome;

typedef struct {
    float event, style, penalty, total;
    float handicap;          /* 0x8c05b768 (0 when no opponents) */
    float modeFactor;        /* 0x8c05b830 */
    int32_t tenths;
    EventRulesOutcome outcome;
} EventRulesScore;

/* Total record score, original 0x8c05c13c. Returns false (leaving *out
 * unchanged) for invalid inputs. CHALLENGE TOPSPEED/TOPSPLITSPEED/
 * AVERAGESPLITSPEED use 0x8c05bbec/0x8c05bb52 and OVERTAKE 0x8c05bd34/
 * 0x8c05bc98 (lane 4.4 port). */
bool eventRulesScore(const EventRulesContext *context, const EventRulesRecord *record,
                     EventRulesScore *out);

/* Components, for differential tests. Each mirrors one original function and
 * is only meaningful for passed records of a scored mode. */
float eventRulesHandicap(const EventRulesContext *context);           /* 0x8c05b768 */
float eventRulesModeFactor(const EventRulesContext *context);         /* 0x8c05b830 */
float eventRulesBase(const EventRulesContext *context, const EventRulesRecord *record); /* 0x8c05bf30 */
float eventRulesStyle(const EventRulesContext *context, const EventRulesRecord *record);/* 0x8c05bfec */
float eventRulesPenalty(const EventRulesContext *context, const EventRulesRecord *record);/* 0x8c05c066 */

#endif
