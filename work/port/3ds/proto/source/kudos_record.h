#ifndef MSR_KUDOS_RECORD_H
#define MSR_KUDOS_RECORD_H
#include "kudos.h"

/* Original result helpers 0x8c0c2fb8 and 0x8c0c3240. Caller retains race
 * attempt/completion/Joker flags; these helpers add the time-success flag and
 * serialize counters only where the original permits it. */
bool kudosRecordTime(KudosRecord *record,int32_t timeMs,int32_t requestedTargetMs);
/* First-stage solo HOTLAP branch of 0x8c01b68e. Joker/profile consumption is
 * owned by the caller; this only updates the event record flags. */
void kudosRecordBegin(KudosRecord *record,bool joker);
/* Owned-car solo HOTLAP branch of 0x8c0c35dc through 0x8c0c37d8.
 * Profile/garage/unlock and record-replacement operations remain separate. */
bool kudosRecordFinish(KudosRecord *record,bool completed,int32_t timeMs,
                        int32_t requestedTargetMs,uint16_t styleTen,uint16_t styleSix,
                        uint16_t penaltyA,uint16_t penaltyB);
/* A timed completion preserves the best time and leaves score eligibility clear. */
bool kudosRecordFinishUnscored(KudosRecord *record,int32_t timeMs,int32_t requestedTargetMs);
void kudosRecordCounters(KudosRecord *record,uint16_t styleTen,uint16_t styleSix,
                         uint16_t penaltyA,uint16_t penaltyB);

/* Whole serializer 0x8c0c3240 on a raw 16-byte profile record: it writes only
 * when record[0] has flag 8 and the live mode (G+0xd8) is 0, 1, 3, 5 or 6.
 * +8 bits 0..9 = style points (G+0x374), bits 10..15 = chains (G+0x376),
 * +10 = penalty A (G+0x37c), +11 = penalty B (G+0x37a). Counters are masked,
 * not clamped. Returns true if it wrote. */
bool kudosRecordSerialize(uint8_t record[16],int32_t mode,uint16_t stylePoints,uint16_t styleChains,
                          uint16_t penaltyA,uint16_t penaltyB);

#endif
