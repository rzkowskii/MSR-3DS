/* Rubber band port (see airubber.h). Ported from the SH-4 disassembly of MSR.BIN and the
 * decode in qa/vehicle-dynamics-scout.md; FMAC = rounded multiply then rounded add. */
#include "airubber.h"
#include "aibrain_math.h"
#include <string.h>

static float RF(const uint8_t *p, uint32_t o){float f;memcpy(&f,p+o,4);return f;}
static void WF(uint8_t *p, uint32_t o, float f){memcpy(p+o,&f,4);}
static int32_t RI(const uint8_t *p, uint32_t o){int32_t v;memcpy(&v,p+o,4);return v;}
static float K(uint32_t u){float f;memcpy(&f,&u,4);return f;}
static float fmac(float fr0,float m,float n){float p=fr0*m;return n+p;}

static uint8_t *REC(AiRubberWorld *w, int32_t i){return w->rec + (int32_t)(i * AIR_REC);}
static float rating(AiRubberWorld *w, int32_t i){
    return RF(w->spec + (int32_t)(RI(REC(w, i), 0) * AIR_SPEC), 0x20);
}

void aiRubberDefaults(AiRubberWorld *w){
    w->boost[0] = 1.0f; w->boost[1] = K(0x40600000u); w->boost[2] = K(0x3e4ccccdu); w->boost[3] = K(0x3b03126fu);
    w->cap = K(0x3fcccccdu);
}

/* 0x8c07ebce */
static float gapFilter(AiRubberWorld *w, float x){
    if (0.0f > x) return x;
    if (x > w->trackLength * K(0x3f000000u)) return 0.0f;
    return x;
}
/* 0x8c07eb70(i, j) */
static float pairK(AiRubberWorld *w, int32_t i, int32_t j){
    float d = (rating(w, j) - rating(w, i)) * K(0x40800000u);
    d = d * d;
    float one = 1.0f;
    if (d > one) d = one;
    float c = K(0x3f59999au);                 /* 0.85 @0x8c0f4f34 */
    return fmac(d, one - c, c);
}
/* 0x8c07eb00(i, j) = (rating_i / rating_j) ^ (log 1.3 / log 5) */
static float ratingPow(AiRubberWorld *w, int32_t i, int32_t j){
    float ratio = rating(w, i) / rating(w, j);
    float e = aiMsrLog(K(0x3fa66666u));
    e = e / aiMsrLog(K(0x40a00000u));
    e = e * aiMsrLog(ratio);
    return aiMsrExp(e);
}

/* 0x8c0af0e8 */
void aiRubberGlobalBoost(AiRubberWorld *w){
    float one = 1.0f;
    int32_t n = w->carCount;
    if (n == 1) { w->boost[0] = one; return; }
    int32_t pos = 0;
    for (int32_t k = 1; k <= n; k++) {
        const uint8_t *a = w->blocks + (w->rankList[k] - w->blocksAddr);
        int32_t car = (int8_t)a[0x121];
        if (RI(REC(w, car), 4) != 0) pos = k;
    }
    if (pos == -1) { w->boost[0] = one; return; }
    float fp = (float)pos;
    float x = (-fp + w->boost[1]) / (float)n;
    float gain = (x > 0.0f) ? K(0x3e4ccccdu) : w->boost[2];   /* 0.2 @0x8c0f769c */
    float tgt = fmac(x, gain, one);
    float t = (float)(w->raceTimeMs / 1000) - RF(REC(w, 0), 0x2c);
    if (K(0x41200000u) > t) tgt = tgt + K(0x3c23d70au);       /* 10 s, +0.01 */
    float s = w->boost[0];
    tgt = tgt - s;
    w->boost[0] = fmac(w->boost[3], tgt, s);
}

static void chain(AiRubberWorld *w, int32_t a, uint32_t link, uint32_t gapOff,
                  float lo, float hi, float fNear, float fFar, float p2){
    float d = fFar - fNear, mzero = K(0x80000000u), acc = 0.0f;
    int32_t cur = a;
    for (;;) {
        int32_t nx = RI(REC(w, cur), link);
        if (nx == -1) break;
        acc = acc + RF(REC(w, cur), gapOff);
        float g = gapFilter(w, acc);
        float range = hi - lo;
        float k = pairK(w, nx, a);
        float T = fmac(k, range, lo);
        float f;
        if (g > T) f = fFar;
        else if (lo > g) f = p2 + ((fNear - p2) * (g + mzero)) / (lo + mzero);
        else f = (((g - lo) * d) / (T - lo)) + fNear;
        f = f * w->boost[0];
        f = f * ratingPow(w, nx, a);
        if (RI(REC(w, nx), 4) == 0) WF(REC(w, nx), 0x48, f);
        cur = nx;
    }
}

/* 0x8c07ebec */
void aiRubberUpdate(AiRubberWorld *w){
    float one = 1.0f;
    if (w->flag1defc == 0) aiRubberGlobalBoost(w); else w->boost[0] = one;
    int32_t n = w->carCount;
    if (w->flag1defc != 0) {
        if (!(n > 1)) { WF(REC(w, 0), 0x44, one); return; }
        for (int32_t i = 0; i < n; i++) {
            int32_t car = w->order[i];
            float q = K(0x3f000000u) / (float)(n - 1);
            float t = (float)(n - i - 1) * q;
            float base = K(0x3f000000u) / (one + one);
            WF(REC(w, car), 0x48, (base + one) - t);
        }
        goto smooth;
    }
    if (w->flag2ee0 != 0) goto smooth;
    {
        float P3 = w->P[3], P4 = w->P[4];
        int32_t M = w->gameMode, D = w->raceType;
        if (M != 1 || D == 3) {
            int32_t a0 = RI(REC(w, 0), 0x204);
            if (a0 != -1) {
                float lo = w->P[5], hi = w->P[6], g = RF(REC(w, 0), 0x20c);
                if (lo > g) g = lo;
                if (g > hi) g = hi;
                WF(REC(w, a0), 0x48, (((P4 - P3) * (g - lo)) / (hi - lo)) + P3);
            } else {
                int32_t b0 = RI(REC(w, 0), 0x208);
                if (b0 == -1) goto smooth;
                float p9 = w->P[9], p10 = w->P[10], lo = w->P[11], hi = w->P[12], g = RF(REC(w, 0), 0x210);
                if (lo > g) g = lo;
                if (g > hi) g = hi;
                WF(REC(w, b0), 0x48, (((p10 - p9) * (g - lo)) / (hi - lo)) + p9);
            }
            goto smooth;
        }
        if (D == 2 || D == 0) {
            for (int32_t i = 0; i < n; i++) { WF(REC(w, i), 0x48, one); WF(REC(w, i), 0x44, one); }
            goto smooth;
        }
        if (D == 1 || (D == 6 && w->word186124 == 9)) {
            for (int32_t i = 0; i < n; i++) if (i != 0) WF(REC(w, i), 0x48, w->P[1]);
            goto smooth;
        }
        int32_t a = w->focusCar;
        float p2 = w->P[2];
        chain(w, a, 0x204, 0x20c, w->P[5], w->P[6], P3 * p2, P4 * p2, p2);
        chain(w, a, 0x208, 0x210, w->P[11], w->P[12], w->P[9] * p2, w->P[10] * p2, p2);
    }
smooth:
    n = w->carCount;
    for (int32_t i = 0; i < n; i++) {
        uint8_t *r = REC(w, i);
        float cur = RF(r, 0x44), tgt = RF(r, 0x48);
        WF(r, 0x44, fmac(tgt - cur, w->P[0], cur));
        if (RF(r, 0x44) > w->cap) WF(r, 0x44, w->cap);
    }
}
