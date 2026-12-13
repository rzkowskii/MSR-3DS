/* See sfx_engine.h.  Float maths is plain single precision, no contraction, to match the SH-4 instruction order. */
#include "sfx_engine.h"
#include <math.h>

static int32_t ftrc(float f)
{
    if (f != f) return 0;                       /* SH-4 ftrc saturates; NaN not reachable from valid inputs */
    if (f >= 2147483648.0f) return 0x7fffffff;
    if (f <= -2147483648.0f) return (int32_t)0x80000000;
    return (int32_t)f;
}

static void put(SfxEvent *ev, int *n, int op, int32_t a, int32_t b)
{
    ev[*n].op = op; ev[*n].a = a; ev[*n].b = b; (*n)++;
}

int sfxLayerStep(SfxLayerVoice *v, float rpm, uint8_t p5, uint8_t p6, const SfxSlot *s, int16_t keyOnHandle, SfxEvent *ev)
{
    int n = 0;
    const SfxLayer *L = v->layer;
    if (!v->started) {                                     /* 0x8c027954: first call starts the voice */
        put(ev, &n, SFX_EV_KEYON, (int32_t)L->key, 0);
        v->handle = keyOnHandle;
        if (v->handle != -1) {
            put(ev, &n, SFX_EV_SETUP0, v->handle, 0);      /* 0x8c089000(h,0) */
            put(ev, &n, SFX_EV_SETUP1, v->handle, 0);      /* 0x8c088f08(h,0) */
            put(ev, &n, SFX_EV_VOL, v->handle, 0);
            put(ev, &n, SFX_EV_SETUP2, v->handle, 0xff);   /* 0x8c089380(h,0xff) */
            if (s->fxFlagB8) {
                put(ev, &n, SFX_EV_FX1, v->handle, 0x66);  /* 0x8c08922e */
                put(ev, &n, SFX_EV_FX2, v->handle, 0xc8);  /* 0x8c0892a2 */
            }
        }
        v->started = 1;
        return n;
    }
    if (L->inLo > rpm || !(L->outHi > rpm)) {              /* outside [inLo, outHi): silence the voice once */
        if (v->vol) { put(ev, &n, SFX_EV_VOL, v->handle, 0); v->vol = 0; }
        return n;
    }
    {
        int32_t iv;
        if (L->inHi > rpm) { float a = rpm - L->inLo; a = L->vol * a; iv = ftrc(a / (L->inHi - L->inLo)); }
        else if (L->outLo > rpm) iv = ftrc(L->vol);
        else { float a = L->outHi - rpm; a = L->vol * a; iv = ftrc(a / (L->outHi - L->outLo)); }
        v->vol = (uint8_t)iv;
    }
    {
        uint32_t prod = (uint32_t)((uint32_t)v->vol * p5) * p6;
        uint32_t q = prod / 65025u;                        /* 0x8c098888 unsigned divide */
        int32_t pitch;
        v->pitch = (int16_t)(ftrc((rpm - L->ref) * 0.048f) + (int16_t)L->pitchQ8);
        pitch = (int32_t)s->dopplerTrim + (int32_t)v->pitch + (int32_t)s->soundPitch;
        put(ev, &n, SFX_EV_VOL, v->handle, (int32_t)q);
        put(ev, &n, SFX_EV_PITCH, v->handle, s->muteFlag60 ? 0x80 : pitch);
    }
    return n;
}

static float clampStep(float cur, uint8_t prev)            /* +-8 per call slew limiter */
{
    float hi = (float)((int)prev + 8), lo = (float)((int)prev - 8);
    if (cur > hi) return hi;
    if (lo > cur) return lo;
    return cur;
}

int sfxOppEngine(SfxOppState *st, const SfxOppIn *in, SfxEvent *ev)
{
    float rpm = in->rpm, o0, o1, load;
    int n = 0, p0, p1;
    if (in->type == 0) {
        if (3000.0f > rpm) o0 = 255.0f;
        else if (9000.0f > rpm) o0 = (255.0f / (3000.0f - 9000.0f)) * (rpm - 9000.0f);
        else o0 = 0.0f;
        if (0.0f > rpm) o1 = 0.0f;
        else if (7000.0f > rpm) o1 = (255.0f / (7000.0f - 0.0f)) * (rpm - 0.0f);
        else o1 = 255.0f;
        p0 = ftrc((rpm - 2600.0f) * 0.028f) + st->basePitch;
        p1 = ftrc((rpm - 4900.0f) * 0.028f) + st->basePitch;
    } else {
        if (4000.0f > rpm) o0 = 255.0f;
        else if (7000.0f > rpm) o0 = (255.0f / (4000.0f - 7000.0f)) * (rpm - 7000.0f);
        else o0 = 0.0f;
        if (2250.0f > rpm) o1 = 0.0f;
        else if (4250.0f > rpm) o1 = (255.0f / (4250.0f - 2250.0f)) * (rpm - 2250.0f);
        else o1 = 255.0f;
        p0 = ftrc((rpm - 2600.0f) * 0.028f) + st->basePitch;
        p1 = ftrc((rpm - 6200.0f) * 0.028f) + st->basePitch;
    }
    p0 = (int16_t)p0; p1 = (int16_t)p1;
    put(ev, &n, SFX_EV_PITCH, st->h[0], (int16_t)p0 + in->dopplerTrim);
    put(ev, &n, SFX_EV_PITCH, st->h[1], (int16_t)p1 + in->dopplerTrim);
    if (in->playerCount > 1) {
        put(ev, &n, SFX_EV_PITCH, st->h[2], (int16_t)p0 + in->dopplerTrim);
        put(ev, &n, SFX_EV_PITCH, st->h[3], (int16_t)p1 + in->dopplerTrim);
    }
    st->prevPitch[0] = (int16_t)p0; st->prevPitch[1] = (int16_t)p1;
    if (in->throttle == 0.0f) load = rpm > 1000.0f ? 160.0f : 116.0f;
    else { float t = rpm - 1000.0f; load = 127.0f + 0.024f * t; }
    if (load > 255.0f) load = 255.0f;
    o0 = clampStep(o0, st->prevOut[0]);
    o1 = clampStep(o1, st->prevOut[1]);
    load = clampStep(load, st->prevLoad);
    if (in->soloIndexPlus1 && in->index != in->soloIndexPlus1 - 1) load = 0.0f;
    if (in->type == 0) {
        put(ev, &n, SFX_EV_VOL, st->h[0], ftrc((o0 * load) / 255.0f));
        put(ev, &n, SFX_EV_VOL, st->h[1], ftrc((o1 * load) / 255.0f));
    } else {
        float a0 = (float)in->atten[0], a1 = (float)in->atten[1];
        put(ev, &n, SFX_EV_VOL, st->h[0], ftrc(((load * o0) * a0) / 65025.0f));
        put(ev, &n, SFX_EV_VOL, st->h[1], ftrc(((load * o1) * a0) / 65025.0f));
        if (in->playerCount > 1) {
            put(ev, &n, SFX_EV_VOL, st->h[2], ftrc(((load * o0) * a1) / 65025.0f));
            put(ev, &n, SFX_EV_VOL, st->h[3], ftrc(((load * o1) * a1) / 65025.0f));
        }
    }
    st->prevOut[0] = (uint8_t)ftrc(o0); st->prevOut[1] = (uint8_t)ftrc(o1); st->prevLoad = (uint8_t)ftrc(load);
    return n;
}

int sfxPitchClamp(int p) { return p < SFX_PITCH_MIN ? SFX_PITCH_MIN : p > SFX_PITCH_MAX ? SFX_PITCH_MAX : p; }

int sfxPitchBend14(int p)
{
    long v = lround(log2((double)sfxPitchClamp(p) / 128.0) * 8192.0);
    return v > 16383 ? 16383 : (int)v;
}

float sfxPitchRatio(int p) { return (float)sfxPitchClamp(p) / 256.0f; }
