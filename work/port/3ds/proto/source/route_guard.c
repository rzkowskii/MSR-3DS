/* Route guard port (see route_guard.h). Source: SH-4 disassembly of MSR.BIN
 * USA Rev A. Compile with -ffp-contract=off: retail FMAC is modelled as a
 * rounded multiply then a rounded add (what the project oracle executes). */
#include "route_guard.h"
#include "aidriver_math.h"
#include <string.h>

static float RF(const uint8_t *p, int o) { float f; memcpy(&f, p + o, 4); return f; }
static void WF(uint8_t *p, int o, float f) { memcpy(p + o, &f, 4); }
static int32_t RI(const uint8_t *p, int o) { int32_t v; memcpy(&v, p + o, 4); return v; }
static void WI(uint8_t *p, int o, int32_t v) { memcpy(p + o, &v, 4); }
static uint32_t RU(const uint8_t *p, int o) { uint32_t v; memcpy(&v, p + o, 4); return v; }
static float K(uint32_t bits) { float f; memcpy(&f, &bits, 4); return f; }
/* SH-4 FMAC FR0,FRm,FRn as two rounded operations. */
static float fmac(float fr0, float m, float n) { volatile float p = fr0 * m; return n + p; }

/* FIPR as the oracle executes it: ((((0 + a0*b0) + a1*b1) + a2*b2) + a3*b3). */
static float fipr3(const float a[3], const float b[3]) {
    volatile float p;
    float s = 0.0f;
    p = a[0] * b[0]; s = s + p;
    p = a[1] * b[1]; s = s + p;
    p = a[2] * b[2]; s = s + p;
    p = 0.0f * 0.0f; s = s + p;
    return s;
}

/* 0x8c02bfdc(dst, src): dst = src * (1/sqrt(fipr(src,src))), returns the length. */
static float normalise(float dst[3], const float src[3]) {
    float s[3] = {src[0], src[1], src[2]};
    float len = aiMsrSqrt(fipr3(s, s));
    float inv = 1.0f / len;
    dst[2] = s[2] * inv;
    dst[1] = s[1] * inv;
    dst[0] = s[0] * inv;
    return len;
}

void rgTrackProgress(const AiPath *path, uint8_t *A, float prev, float cur) {
    float lap = path->lapLength;
    float k = K(0x45800000u);                  /* 4096.0 at 0x8c0a3660 */
    float f6 = prev * k;
    float f14 = prev - cur;
    if (!(prev == cur)) WF(A, 0x1c, f6 / f14);
    const uint8_t *seg = aiPathAt(path, RU(A, 4));
    const uint8_t *ps = aiPathAt(path, RU(seg, 0x24));
    float len = RF(seg, 0x0c) - RF(ps, 0x0c);
    if (0.0f > len) len = len + lap;
    if (!(prev == cur)) {
        float f4 = prev * len;
        WF(A, 0x1c, f6 / f14);
        f4 = f4 / f14;
        WF(A, 0x38, f4 + RF(ps, 0x0c));
    }
    float d = RF(A, 0x38) + lap;
    WF(A, 0x38, d);
    WF(A, 0x38, aiMsrFmod(d, lap));
}

float rgHeadingDot(const uint8_t *car) {
    float axis[3], vel[3], a[3], v[3];
    memcpy(axis, car + 0x20, 12);
    memcpy(vel, car + 0x40, 12);
    normalise(a, axis); a[1] = 0.0f; normalise(a, a);
    normalise(v, vel); v[1] = 0.0f; normalise(v, v);
    return fipr3(a, v);
}

int32_t rgWrongWayStep(uint8_t *car, float progress, float dot) {
    int32_t n;
    if (RF(car, 0x3e0) > progress && !(dot > 0.0f)) n = RI(car, 0x3e4) + 1;
    else n = 0;
    WI(car, 0x3e4, n);
    WF(car, 0x3e0, progress);
    return n;
}

int rgWrongWayShown(const uint8_t *car) { return RI(car, 0x3e4) > 0x3c; }

void rgStuckEnterReverse(uint8_t *A, float stateParam) {
    A[0x133] = 0; A[0x12c] = 2; A[0x12d] = 0;
    WF(A, 0xa4, 0.0f); WF(A, 0x110, 0.0f); WF(A, 0xb4, stateParam);
}

void rgStuckDebounce(int32_t cnt[6], int32_t prev[6]) {
    for (int k = 0; k < 6; k++) {
        if (cnt[k] == prev[k]) cnt[k] = 0;
        prev[k] = cnt[k];
    }
}

static int ray(const RgStuckHooks *h, const float o[3], const float d[3], float *out) {
    return h && h->ray ? h->ray(h->ctx, o, d, out, 4.0f) : 0;
}
static void call(void (*f)(void *, uint8_t *), const RgStuckHooks *h, uint8_t *A) { if (f) f(h->ctx, A); }

static void resetState(uint8_t *A, const RgStuckParams *p, const RgStuckHooks *h) {
    WF(A, 0xdc, p->resetParam);
    WF(A, 0xd8, 0.0f);
    A[0x12c] = 0; A[0x12d] = 1;
    if (h) { call(h->resetA, h, A); call(h->resetB, h, A); }
}

void rgStuckStep(uint8_t *A, const uint8_t *car, int32_t *count, const RgStuckParams *p,
                 const RgStuckHooks *h) {
    float vx = RF(car, 0x40), vz = RF(car, 0x48);
    *count = *count + 1;
    if (!(*count >= p->frameGate)) {
        float s2 = fmac(vx, vx, vz * vz);
        float t2 = p->minSpeed * p->minSpeed;
        if (s2 > t2) return;
    }
    if (h) call(h->tracker, h, A);
    A[0x12e] = 0;
    if (*(const uint16_t *)(const void *)(car + 0x344) != 1) { resetState(A, p, h); return; }
    A[0x11c] = 0;
    if (A[0x120] == 0) return;                 /* human-driven car: nothing else */

    float absd;
    {
        float ang = aiMsrAtan2(-RF(car, 0x354), -RF(car, 0x35c));
        float a = aiMsrRadTo4096(ang);
        float w = K(0x44800000u) - a;          /* 1024 */
        w = w + 4096.0f;
        float wall = aiMsrFmod(w, 4096.0f);
        float hd = RF(A, 0x78);
        if (RI(A, 0x114) == -1) {
            hd = hd + 2048.0f;
            if (hd > 2048.0f) hd = hd - 4096.0f;
            else if (-2048.0f > hd) hd = hd + 4096.0f;
        }
        float d = wall - hd;
        if (d > 2048.0f) d = d - 4096.0f;
        else if (-2048.0f > d) d = d + 4096.0f;
        d = aiMsrFmod(d, 4096.0f);
        absd = (0.0f > d) ? -d : d;
    }
    float out[4] = {0};
    float P[3], Q[3];
    int8_t st = (int8_t)A[0x12c];
    float speed = aiMsrSqrt(fmac(vx, vx, vz * vz));
    if (st == 0 || st == 4) {
        P[0] = -RF(car, 0x20); P[1] = RF(car, 0x24); P[2] = -RF(car, 0x28);
        Q[0] = RF(A, 0x20); Q[1] = RF(A, 0x24); Q[2] = RF(A, 0x28);
        int hit = ray(h, Q, P, &out[3]);
        if (hit == 0 && !(1024.0f > absd)) goto fail;
        if (!(K(0x3e19999au) > speed) && !(RF(A, 0x110) > 30.0f)) goto fail;
        WF(A, 0x2c, RF(A, 0x20)); WF(A, 0x30, RF(A, 0x24)); WF(A, 0x34, RF(A, 0x28));
        WF(A, 0x110, RF(A, 0x110) + 1.0f);
        Q[0] = RF(A, 0x20); Q[1] = RF(A, 0x24); Q[2] = RF(A, 0x28);
        P[0] = P[0] * -1.0f; P[2] = P[2] * -1.0f;
        hit = ray(h, Q, P, &out[2]);
        if (hit != 0) {
            if (A[0x12c] == 0) {
                A[0x133] = 0; A[0x12c] = 3; WF(A, 0xa4, 0.0f); WF(A, 0xb4, p->stateParam);
                WF(A, 0xbc, 0.0f);
                return;
            }
            if (h) call(h->resume, h, A);
            return;
        }
        if (RF(A, 0x110) > 10.0f) { rgStuckEnterReverse(A, p->stateParam); WF(A, 0x110, 0.0f); }
        WF(A, 0xbc, 0.0f);
        return;
    }
    P[0] = RF(car, 0x20); P[1] = RF(car, 0x24); P[2] = RF(car, 0x28);
    Q[0] = RF(A, 0x20); Q[1] = RF(A, 0x24); Q[2] = RF(A, 0x28);
    if (!(K(0x3e19999au) > speed)) return;
    WF(A, 0x110, RF(A, 0x110) + 1.0f);
    WF(A, 0x2c, RF(A, 0x20)); WF(A, 0x30, RF(A, 0x24)); WF(A, 0x34, RF(A, 0x28));
    {
        int hit = ray(h, Q, P, &out[0]);
        if (hit == 0 && !(1024.0f > absd)) {
            if (RF(A, 0x110) > 10.0f) rgStuckEnterReverse(A, p->stateParam);
            return;
        }
        Q[0] = RF(A, 0x20); Q[1] = RF(A, 0x24); Q[2] = RF(A, 0x28);
        P[0] = P[0] * -1.0f; P[2] = P[2] * -1.0f;
        hit = ray(h, Q, P, &out[0]);
        if (hit != 0) return;
        if ((int8_t)A[0x12c] > 2) {
            if (RF(A, 0x110) > 10.0f) rgStuckEnterReverse(A, p->stateParam);
            return;
        }
        if (RF(A, 0x110) > 10.0f) { A[0x12c] = 3; WF(A, 0xa4, 0.0f); }
        return;
    }
fail:
    resetState(A, p, h);
    WF(A, 0xbc, 0.0f);
}

void rgHandToAi(const AiPath *path, uint8_t *car, uint8_t *A, const RgStuckHooks *h) {
    WI(car, 0x418, 0);
    A[0x120] = 1;
    if (h) call(h->tracker, h, A);
    WF(A, 0xd8, 0.0f);
    WF(A, 0xdc, K(0x41a00000u));               /* 20.0 at 0x8c0a57b4 */
    const uint8_t *seg = aiPathAt(path, RU(A, 4));
    int16_t idx; memcpy(&idx, seg + 0x28, 2);
    WI(A, 0x118, idx);
}
