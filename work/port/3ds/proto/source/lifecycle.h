/* lifecycle.h - applet suspend/sleep/resume/exit state for the 3DS port (item 6.3).
 * Pure state machine (host-testable) plus a 3DS-only aptHook binding. */
#ifndef MSR_LIFECYCLE_H
#define MSR_LIFECYCLE_H
#include <stdint.h>

typedef enum { LC_EV_SUSPEND, LC_EV_RESTORE, LC_EV_SLEEP, LC_EV_WAKEUP, LC_EV_EXIT, LC_EV_COUNT } LcEvent;

typedef struct {
    void (*audioPause)(void *ud);    /* mute + stop feeding the DSP */
    void (*audioResume)(void *ud);   /* restore master volume */
    void (*flushSave)(void *ud);     /* write a dirty profile before power may vanish */
    void *ud;
} LcHooks;

typedef struct {
    LcHooks hooks;
    int suspended;          /* HOME menu / applet in front */
    int asleep;             /* lid closed */
    int audioPaused;        /* hooks.audioPause called, resume pending */
    int exitRequested;
    int resyncClock;        /* main loop must zero dt/step debt on next frame */
    uint32_t counts[LC_EV_COUNT];
    uint32_t pauseCalls, resumeCalls, flushCalls;
} Lifecycle;

void lifecycleReset(Lifecycle *lc, const LcHooks *hooks);
void lifecycleEvent(Lifecycle *lc, LcEvent ev);      /* idempotent, nesting-safe */
int  lifecycleConsumeResync(Lifecycle *lc);          /* 1 once after any resume */
int  lifecycleActive(const Lifecycle *lc);           /* 1 when game may simulate */

#ifdef __3DS__
void lifecycleInstall3ds(Lifecycle *lc);              /* aptHook binding */
void lifecycleUninstall3ds(void);
#endif
#endif
