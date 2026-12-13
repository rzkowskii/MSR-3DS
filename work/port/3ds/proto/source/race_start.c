#include "race_start.h"
#include <math.h>
#include <string.h>

void raceStartReset(RaceStart *s, bool flyby)
{
    int32_t hud = s->hudState;            /* static data, not reset by a race (initial 3) */
    memset(s, 0, sizeof *s);
    s->hudState = hud;
    s->intro = 1;                         /* 0x8c073bb0 */
    if (flyby) s->stamp = s->seconds + RACE_START_FLYBY_PARK;   /* 0x8c073f68 flyby branch */
    else { s->intro = 0; s->stamp = s->seconds; }               /* immediate branch */
}

void raceStartFlybyEnd(RaceStart *s)
{
    s->intro = 0;
    s->stamp = s->seconds;                /* fr14 = now read at 0x8c07425e, stored at 0x8c074438 */
}

bool raceStartTimer(RaceStart *s, float refresh, bool paused)
{
    if (!isfinite(refresh) || refresh < 20 || refresh > 120) return false;
    if (!paused) {
        float frames = s->frames + 1.0f;
        s->frames = frames;
        s->seconds = frames / refresh;
    }
    return true;
}

bool raceStartPresentation(RaceStart *s)
{
    if (s->intro) return false;
    float limit = s->stamp + RACE_START_GO_SECONDS;  /* fadd fr3,fr2 */
    if (!(s->seconds > limit)) return false;          /* fcmp/gt fr2,fr0 */
    if (s->go) return false;
    s->go = 1;
    return true;
}

bool raceStartHeld(const RaceStart *s, float delay)
{
    if (!s->go) return true;
    float release = s->stamp + delay;     /* fadd fr15,fr3 */
    return release > s->seconds;          /* fcmp/gt fr0,fr3 */
}

static void enter(RaceStart *s, RaceStartHud *h, int digit, float param, int from, int to, uint32_t sound, bool p0)
{
    h->digit = digit;
    h->param = param;
    if (s->hudState == from) {
        if (p0) h->sound = sound;
        s->hudState = to;
    }
    h->drawn = true;
}

RaceStartHud raceStartHud(RaceStart *s, int player, float delay, bool blocked)
{
    RaceStartHud h = { -1, 0.0f, 0u, false };
    if (blocked || s->intro) return h;
    bool p0 = player == 0;
    float elapsed = s->seconds - s->stamp;          /* fsub fr3,fr4 */
    float left = delay - elapsed;                   /* fsub fr4,fr2 */
    float r = left + 1.0f;                          /* fadd fr13,fr15 */
    if (r > 4.0f) {
        float hide = delay + -3.0f;                 /* fadd fr12,fr14 */
        int whole = (int)r;                         /* ftrc (truncation) */
        if (r > hide) return h;
        h.digit = whole;
        h.param = r - (float)whole;
        s->hudState = 3;
        h.drawn = true;
    } else if (r > 3.0f) enter(s, &h, 3, r + -3.0f, 3, 2, RACE_START_SOUND_3, p0);
    else if (r > 2.0f) enter(s, &h, 2, r + -2.0f, 2, 1, RACE_START_SOUND_2, p0);
    else if (r > 1.0f) enter(s, &h, 1, r + -1.0f, 1, 0, RACE_START_SOUND_1, p0);
    else if (r > -1.0f) enter(s, &h, 0, r + 1.0f, 0, 3, RACE_START_SOUND_GO, p0);
    return h;
}

bool raceStartExitDue(float now, float finishStamp)
{
    if (finishStamp == 0.0f) return false;          /* fcmp/eq fr2,fr3 with fr2 = 0 */
    float since = now - finishStamp;                /* fsub fr3,fr15 */
    if (!(since > 2.0f)) return false;              /* fldi1 + fadd = 2.0, fcmp/gt fr3,fr15 */
    if (15.0f > since) return false;                /* fcmp/gt fr15,fr2 with fr2 = 15.0 */
    return true;
}

unsigned raceStartGoFrame(float refresh)
{
    RaceStart s = {0};
    s.hudState = 3;
    raceStartReset(&s, false);
    for (unsigned frame = 1; frame < 100000; frame++) {
        if (!raceStartTimer(&s, refresh, false)) return 0;
        if (raceStartPresentation(&s)) return raceStartHeld(&s, RACE_START_DEFAULT_DELAY) ? 0 : frame;
    }
    return 0;
}
