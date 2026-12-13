#ifndef MSR_KUDOS_H
#define MSR_KUDOS_H
#include <stdbool.h>
#include <stdint.h>

/* Reviewed HOTLAP record-scoring interface. Live writers of these inputs and
 * event/profile setup must be verified separately from this arithmetic. */
typedef struct {
    int32_t targetMs, slowMs, chapter, chapterCount;
    float carScale, timeAdjustment, chapterAdjustment;
} KudosContext;

typedef struct {
    uint8_t flags;
    int16_t requestedTargetHundreds;
    int32_t timeMs;
    uint16_t styleTenBits;
    uint8_t styleSixBits, penaltyA, penaltyB;
} KudosRecord;

typedef enum { KUDOS_UNATTEMPTED, KUDOS_ABORTED, KUDOS_FAILED, KUDOS_PASSED } KudosOutcome;
typedef struct {
    float event, style, penalty, total;
    int32_t tenths;
    KudosOutcome outcome;
} KudosScore;

bool kudosHotlap(const KudosContext *context, const KudosRecord *record, KudosScore *score);

#endif
