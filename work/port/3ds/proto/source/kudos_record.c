#include "kudos_record.h"
#include <string.h>

void kudosRecordBegin(KudosRecord *record,bool joker)
{
    record->flags=(record->flags&~(4|8|16))|3;
    if (joker) record->flags|=16;
}

bool kudosRecordTime(KudosRecord *record,int32_t timeMs,int32_t requestedTargetMs)
{
    if (!record || timeMs<0 || timeMs>36000000 || requestedTargetMs<=0 || requestedTargetMs>=36000000) return false;
    record->timeMs=timeMs;
    /* The source stores the quotient into a short, retaining the low bits. */
    uint16_t coarse=(uint16_t)(requestedTargetMs/100);
    memcpy(&record->requestedTargetHundreds,&coarse,sizeof coarse);
    if (timeMs<=requestedTargetMs) record->flags|=8;
    return true;
}

void kudosRecordCounters(KudosRecord *record,uint16_t styleTen,uint16_t styleSix,
                         uint16_t penaltyA,uint16_t penaltyB)
{
    if (!(record->flags&8)) return;
    record->styleTenBits=styleTen&1023;
    record->styleSixBits=styleSix&63;
    record->penaltyA=penaltyA&255;
    record->penaltyB=penaltyB&255;
}

bool kudosRecordFinish(KudosRecord *record,bool completed,int32_t timeMs,
                        int32_t requestedTargetMs,uint16_t styleTen,uint16_t styleSix,
                        uint16_t penaltyA,uint16_t penaltyB)
{
    if (!record) return false;
    KudosRecord candidate=*record;
    if (!kudosRecordTime(&candidate,timeMs,requestedTargetMs)) return false;
    if (completed) {
        candidate.flags|=4;
        kudosRecordCounters(&candidate,styleTen,styleSix,penaltyA,penaltyB);
    }
    *record=candidate;
    return true;
}

/* Timing-only completion. Leave the attempted and target flags clear so later
 * attribution and progression do not treat this time as a credited result. */
bool kudosRecordFinishUnscored(KudosRecord *record,int32_t timeMs,int32_t requestedTargetMs)
{
    if (!record) return false;
    record->flags=(uint8_t)((record->flags&~(2|8|16))|4);
    bool oldValid=record->timeMs>0 && record->timeMs<36000000;
    if (timeMs>0 && timeMs<36000000 && (!oldValid || timeMs<record->timeMs)) record->timeMs=timeMs;
    if (requestedTargetMs>0 && requestedTargetMs<36000000) {
        uint16_t coarse=(uint16_t)(requestedTargetMs/100);
        memcpy(&record->requestedTargetHundreds,&coarse,sizeof coarse);
    }
    return true;
}

bool kudosRecordSerialize(uint8_t record[16],int32_t mode,uint16_t stylePoints,uint16_t styleChains,
                          uint16_t penaltyA,uint16_t penaltyB)
{
    if (!record || !(record[0]&8)) return false;
    if (mode!=0 && mode!=1 && mode!=3 && mode!=5 && mode!=6) return false;
    uint16_t style=(uint16_t)((stylePoints&1023u)|((styleChains&63u)<<10));
    record[8]=(uint8_t)style;
    record[9]=(uint8_t)(style>>8);
    record[10]=(uint8_t)penaltyA;
    record[11]=(uint8_t)penaltyB;
    return true;
}
