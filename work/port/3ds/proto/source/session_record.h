#ifndef MSR_SESSION_RECORD_H
#define MSR_SESSION_RECORD_H
/* HOTFIX-3.1: KudosRecord <-> 16-byte profile race record (0x694 + 16*race), shared by
 * main.c (sessionBeginAttempt / sessionCommit) and the host tests. +1 driver and +12
 * extra are kept from the stored record. */
#include "kudos.h"
#include "saves_profile.h"

KudosRecord sessionKudosFromSaved(const SavesRaceRecord *r);
KudosRecord sessionKudosBeginFromSaved(const SavesRaceRecord *r);
KudosRecord sessionKudosBeginWithJoker(const SavesRaceRecord *r, bool joker);
void sessionSavedFromKudos(SavesRaceRecord *r, const KudosRecord *k);

#endif
