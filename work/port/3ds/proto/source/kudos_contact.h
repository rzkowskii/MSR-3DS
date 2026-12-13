#ifndef MSR_KUDOS_CONTACT_H
#define MSR_KUDOS_CONTACT_H
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    int16_t penaltyA,penaltyB;
    float cooldown,advantageStamp;
    int32_t progress,maxProgress;
} KudosContact;

/* Original 0x8c052fde and 0x8c053106. Raw contact flags/classification and the
 * source clock/progress units remain caller-owned; no inferred collision type. (queue G4) */
bool kudosContactHit(KudosContact *state,float now,uint16_t flags,
                      int16_t classification,bool eligible);
bool kudosContactTick(KudosContact *state,float now,bool eligible);
/* Caller dispatch at 0x8c03bf06..0x8c03bf44: flag 2 alone does not call Hit. */
bool kudosContactFrame(KudosContact *state,float now,uint16_t flags,
                        int16_t classification,bool eligible);
#endif
