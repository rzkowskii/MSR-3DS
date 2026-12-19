#ifndef MSR_TIME_TRIAL_H
#define MSR_TIME_TRIAL_H
#include "frontend_session.h"

/* Only paged menu actions may access the card. A successful launch returns a
 * copy of the car and its vehicle row, independent of the current garage slot. */
const char *timeTrialRequest(FsessStore *store, MenusFlow *flow, MenusTrialRequest op, MenusTrialEntry *out);
#endif
