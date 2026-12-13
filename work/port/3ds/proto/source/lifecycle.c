/* lifecycle.c - see lifecycle.h.  Clean-room; no retail code. */
#include "lifecycle.h"
#include <string.h>

void lifecycleReset(Lifecycle *lc, const LcHooks *hooks)
{
    memset(lc, 0, sizeof(*lc));
    if (hooks) lc->hooks = *hooks;
}

static void pauseAudio(Lifecycle *lc)
{
    if (lc->audioPaused) return;
    lc->audioPaused = 1; lc->pauseCalls++;
    if (lc->hooks.audioPause) lc->hooks.audioPause(lc->hooks.ud);
}

static void maybeResume(Lifecycle *lc)
{
    if (lc->suspended || lc->asleep || lc->exitRequested || !lc->audioPaused) return;
    lc->audioPaused = 0; lc->resumeCalls++; lc->resyncClock = 1;
    if (lc->hooks.audioResume) lc->hooks.audioResume(lc->hooks.ud);
}

void lifecycleEvent(Lifecycle *lc, LcEvent ev)
{
    if ((unsigned)ev >= LC_EV_COUNT) return;
    lc->counts[ev]++;
    switch (ev) {
    case LC_EV_SUSPEND: lc->suspended = 1; pauseAudio(lc); break;
    case LC_EV_SLEEP:
        if (!lc->asleep) { lc->flushCalls++; if (lc->hooks.flushSave) lc->hooks.flushSave(lc->hooks.ud); }
        lc->asleep = 1; pauseAudio(lc); break;
    case LC_EV_RESTORE: lc->suspended = 0; maybeResume(lc); break;
    case LC_EV_WAKEUP:  lc->asleep = 0; maybeResume(lc); break;
    case LC_EV_EXIT:
        if (!lc->exitRequested) { lc->flushCalls++; if (lc->hooks.flushSave) lc->hooks.flushSave(lc->hooks.ud); }
        lc->exitRequested = 1; pauseAudio(lc); break;
    default: break;
    }
}

int lifecycleConsumeResync(Lifecycle *lc) { int r = lc->resyncClock; lc->resyncClock = 0; return r; }
int lifecycleActive(const Lifecycle *lc) { return !lc->suspended && !lc->asleep && !lc->exitRequested; }

#ifdef __3DS__
#include <3ds.h>
#include "soak.h"
static aptHookCookie s_cookie;
static int s_installed;
static void hookCb(APT_HookType h, void *p)
{
    Lifecycle *lc = (Lifecycle *)p;
    switch (h) {
    case APTHOOK_ONSUSPEND: lifecycleEvent(lc, LC_EV_SUSPEND); break;
    case APTHOOK_ONRESTORE: lifecycleEvent(lc, LC_EV_RESTORE); break;
    case APTHOOK_ONSLEEP:   lifecycleEvent(lc, LC_EV_SLEEP); break;
    case APTHOOK_ONWAKEUP:  lifecycleEvent(lc, LC_EV_WAKEUP); break;
    case APTHOOK_ONEXIT:    lifecycleEvent(lc, LC_EV_EXIT); break;
    default: break;
    }
    soakRunApt((int)h);   /* soak record of lid and HOME (queue F3) */
}
void lifecycleInstall3ds(Lifecycle *lc) { if (!s_installed) { aptHook(&s_cookie, hookCb, lc); s_installed = 1; soakRunStart(); } }
void lifecycleUninstall3ds(void) { if (s_installed) { aptUnhook(&s_cookie); s_installed = 0; soakRunFinish(); } }
#endif
