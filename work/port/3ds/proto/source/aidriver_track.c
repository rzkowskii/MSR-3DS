/* Port of 0x8c0a4346..0x8c0a44fd and 0x8c0a39c8..0x8c0a3a2b (SH-4 disassembly of MSR.BIN). */
#include "aidriver_track.h"
#include "aidriver_math.h"
#include <string.h>

static float RF(const uint8_t *p, int o) { float f; memcpy(&f, p + o, 4); return f; }
static void WF(uint8_t *p, int o, float f) { memcpy(p + o, &f, 4); }
static uint32_t RU(const uint8_t *p, int o) { uint32_t v; memcpy(&v, p + o, 4); return v; }
static void WU(uint8_t *p, int o, uint32_t v) { memcpy(p + o, &v, 4); }

float aiPathCrossing(const uint8_t *seg, float x, float z) {
    float a = aiMsr4096ToRad(RF(seg, 0x1c));
    float k = 4096.0f;
    float c1 = aiMsrSin(a) * k;
    float c2 = aiMsrCos(a) * k;
    float dx = x - RF(seg, 0);
    float dz = z - RF(seg, 8);
    float t = -c2;
    t = t * dz;
    float p = dx * c1; t = t + p;
    return t * 0.000244140625f;
}

/* FPSCR.DN = 1 (retail 0x00040001): denormal operands count as zero. The lane words hold small
 * integers (lane tags 0..3) that are denormal as floats, so this matters here. */
static float dn(float x) { uint32_t u; memcpy(&u, &x, 4); if (!(u & 0x7f800000u)) u &= 0x80000000u; memcpy(&x, &u, 4); return x; }

static float cross(const AiPath *path, const uint8_t *A, int field) {
    return aiPathCrossing(aiPathAt(path, RU(A, field)), RF(A, 0x20), RF(A, 0x28));
}

void aiTrackerStep(const AiPath *path, uint8_t *const *order, int32_t n, const float *laneScale,
                   const AiTrackHooks *h) {
    for (int32_t c = 1; c <= n; c++) {
        uint8_t *S = order[c];
        float lp = cross(path, S, 8);
        float lc = cross(path, S, 4);
        float prog = RF(S, 0x38);
        while (lc > 0.0f) {
            if (RF(S, 0xd8) == 0.0f && (int8_t)S[0x133] == 0 && !((int8_t)S[0x134] >= 50)) S[0x134] = (uint8_t)(S[0x134] + 1);
            WU(S, 8, RU(S, 4));
            uint8_t *cur = aiPathAt(path, RU(S, 4));
            if (RU(cur, 0x20) != 0) {
                if (h && h->junction) h->junction(h->ctx, S);
            } else {
                uint32_t last = aiPathAddr(path, path->base) + (uint32_t)(path->count - 1) * AI_SEG_SIZE;
                if (RU(S, 8) == last) WU(S, 4, aiPathAddr(path, path->base));
                else WU(S, 4, RU(S, 4) + AI_SEG_SIZE);
            }
            if (S[0x12e] == 2 && aiPathAt(path, RU(S, 4))[0x2a] == 0) S[0x12e] = 0;
            lp = cross(path, S, 8);
            lc = cross(path, S, 4);
        }
        while (0.0f > lp) {
            uint8_t *cur = aiPathAt(path, RU(S, 4));
            uint32_t prev = RU(cur, 0x24);
            WU(S, 4, prev);
            WU(S, 8, RU(aiPathAt(path, prev), 0x24));
            if (RU(aiPathAt(path, RU(S, 4)), 0x20) != 0 && S[0x122] != 0) S[0x122] = 0;
            lp = cross(path, S, 8);
            lc = cross(path, S, 4);
            WU(S, 0x140, 5);
        }
        int32_t idx = (int8_t)S[0x121];
        uint8_t *cur = aiPathAt(path, RU(S, 4));
        WF(S, 0x10, dn(dn(RF(cur, 0x2c + 4 * idx)) * dn(laneScale[idx])));
        S[0x132] = (uint8_t)(RU(cur, 0x2c + 4 * (int8_t)S[0x121]) & 3u);
        if (h && h->target) h->target(h->ctx, S, lp, lc);
        if (h && h->progress) h->progress(h->ctx, S, prog);
        if (h && h->after) h->after(h->ctx, S);
    }
}
