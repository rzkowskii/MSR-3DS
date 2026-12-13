#ifndef MSR_LOAD_PROGRESS_H
#define MSR_LOAD_PROGRESS_H
#include <stdbool.h>

/* Called between bounded work units. Returning false requests cleanup. */
typedef bool (*LoadContinue)(void *context);

static inline bool loadContinue(LoadContinue callback, void *context)
{
    return !callback || callback(context);
}

#endif
