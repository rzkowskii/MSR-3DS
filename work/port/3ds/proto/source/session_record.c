#include "session_record.h"
#include "kudos_record.h"

KudosRecord sessionKudosFromSaved(const SavesRaceRecord *r)
{
	return (KudosRecord){.flags=r->flags,.requestedTargetHundreds=r->target100,.timeMs=r->value4,
	    .styleTenBits=(uint16_t)(r->style&0x3ffu),.styleSixBits=(uint8_t)(r->style>>10),.penaltyA=r->penaltyA,.penaltyB=r->penaltyB};
}

KudosRecord sessionKudosBeginWithJoker(const SavesRaceRecord *r, bool joker)
{
	KudosRecord attempt=sessionKudosFromSaved(r);
	kudosRecordBegin(&attempt,joker);
	return attempt;
}

KudosRecord sessionKudosBeginFromSaved(const SavesRaceRecord *r)
{
	return sessionKudosBeginWithJoker(r,false);
}

void sessionSavedFromKudos(SavesRaceRecord *r, const KudosRecord *k)
{
	r->flags=k->flags;r->target100=k->requestedTargetHundreds;r->value4=k->timeMs;
	r->style=(uint16_t)(k->styleTenBits|((unsigned)k->styleSixBits<<10));
	r->penaltyA=k->penaltyA;r->penaltyB=k->penaltyB;
}
