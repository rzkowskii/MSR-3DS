/* AI target speed profile, see ai_speed.h. MSR.BIN loaded at 0x8c010000. Float operation order is
 * the original's; FMAC is a rounded multiply then a rounded add (as in the project oracle). */
#include "ai_speed.h"
#include "ai_roster.h"
#include "aibrain_math.h"
#include "aidriver_math.h"

#define G          0x8c186044u
#define NCARS      (G + 0xb4u)
#define AREAROW    (G + 0x1dee4u)
#define RAIN       (G + 0x1def0u)
#define FIXEDGRIP  (G + 0x1defcu)
#define REC        0x8c1a2ae4u
#define SPECS      0x8c191c48u
#define GRIPTAB    0x8c0f75a8u   /* 24 bytes per area: grip, exponent, two load factors */
#define RAINTAB    0x8c1076bcu   /* 6 floats */
#define GRIP       0x8c114a60u
#define EXPONENT   0x8c114a64u
#define WORDSCALE  0x8c114a68u   /* 6 floats */
#define SMOOTH     0x8c114ae8u
#define COUNTER    0x8c114aecu
#define LOAD       0x8c114af0u   /* 4 floats */
#define SEED       0x8c114b04u
#define PERCAR     0x8c54d398u   /* float per car */
#define NSEG       0x8c5489ccu
#define SEGBASE    0x8c5489d0u
#define BRANCHES   0x8c5489d4u
#define NBRANCH    0x8c548af0u
#define JUNCTIONS  0x8c547e3cu   /* 48 bytes: branch bases, +44 last segment */
#define MATH_ERRNO 0x8c545754u

void ai_8c0ae9a2(AiMem *m){
    uint32_t row = GRIPTAB + aiR32(m, AREAROW) * 24u;
    aiW32(m, GRIP, aiR32(m, row));
    aiW32(m, EXPONENT, aiR32(m, row + 4));
    aiW32(m, LOAD, aiR32(m, row + 8));
    aiW32(m, LOAD + 4, aiR32(m, row + 12));
    if (aiR32(m, FIXEDGRIP)) {
        aiW32(m, GRIP, 0x3ccccccdu);                 /* 0.025 */
        for (uint32_t k = 0; k < 4; k++) aiW32(m, LOAD + 4u * k, 0);
    } else {
        aiW32(m, LOAD + 8, 0x3f000000u);
        aiW32(m, LOAD + 12, 0x3f800000u);
    }
    int32_t wet = aiRS32(m, RAIN) % 6;               /* 0x8c02fb40: signed remainder */
    aiWF(m, GRIP, aiRF(m, GRIP) * aiRF(m, RAINTAB + (uint32_t)wet * 4u));
    aiW32(m, SEED, 0x01234124u);
    for (int32_t i = 0; i < aiRS32(m, NCARS) && !m->faults; i++) aiW32(m, PERCAR + 4u * (uint32_t)i, 0x3f000000u);
    aiW32(m, COUNTER, 0);
}

void ai_8c0ae686(AiMem *m, uint32_t base, int32_t n, uint32_t closed){
    float buf[AI_SPEED_MAX_SEGS];
    if (n > AI_SPEED_MAX_SEGS) { (void)aiR8(m, 0xffffffffu); return; }  /* the original overruns its stack */
    aiMsrErrno = 0;
    for (int32_t i = 0; i < n && !m->faults; i++) {
        uint32_t prev, cur = base + 68u * (uint32_t)i, next;
        if (closed) {
            prev = base + 68u * (uint32_t)((n + i - 1) % n);
            next = base + 68u * (uint32_t)((i + 1) % n);
        } else {
            if (i == 0 || i == n - 1) continue;
            prev = cur - 68u;
            next = cur + 68u;
        }
        float cx = aiRF(m, cur), cz = aiRF(m, cur + 8);
        float e1x = aiRF(m, next) - cx, e1z = aiRF(m, next + 8) - cz;
        float e0x = cx - aiRF(m, prev), e0z = cz - aiRF(m, prev + 8);
        float zz = e1z * e1z, xx = e1x * e1x;
        float len = __builtin_sqrtf(xx + zz);
        float inv = 1.0f / len;
        float ux = e1x * inv, uz = e1z * inv;
        float a = e0z * ux, b = e0x * uz;
        float y = b - a;
        float c = e0z * uz, d = ux * e0x;
        float x = d + c;
        float k = aiMsrAtan2(y, x) / len;
        if (0.0f > k) k = -k;
        if (k * k > 1e-7f) {
            float p = aiMsrExp(aiRF(m, EXPONENT) * aiMsrLog(k)) + 1e-5f;
            for (uint32_t j = 0; j < 6; j++)
                aiWF(m, cur + 44u + 4u * j, __builtin_sqrtf(aiRF(m, WORDSCALE + 4u * j) * aiRF(m, GRIP) / p));
        } else {
            for (uint32_t j = 0; j < 6; j++) aiWF(m, cur + 44u + 4u * j, 100.0f);
        }
    }
    if (aiMsrErrno) aiW32(m, MATH_ERRNO, (uint32_t)aiMsrErrno);   /* as the libm wrappers store it */
    if (aiR32(m, SMOOTH)) {
        for (uint32_t j = 0; j < 6; j++) {
            uint32_t off = 44u + 4u * j;
            for (int32_t i = 0; i < n && !m->faults; i++) {
                uint32_t cur = base + 68u * (uint32_t)i;
                uint32_t prev = base + 68u * (uint32_t)((n + i - 1) % n);
                uint32_t next = base + 68u * (uint32_t)((i + 1) % n);
                if (!closed) {
                    if (i == 0) { buf[i] = aiRF(m, next + off); continue; }
                    if (i == n - 1) { buf[i] = aiRF(m, prev + off); continue; }
                    prev = cur - 68u;
                    next = cur + 68u;
                }
                float t = 2.0f * aiRF(m, cur + off);
                t = t + aiRF(m, prev + off);
                t = t + aiRF(m, next + off);
                buf[i] = t * 0.25f;
            }
            for (int32_t i = 0; i < n && !m->faults; i++) aiWF(m, base + 68u * (uint32_t)i + off, buf[i]);
        }
    }
    for (int32_t i = 0; i < n && !m->faults; i++)
        for (uint32_t j = 0; j < 6; j++) {
            uint32_t at = base + 68u * (uint32_t)i + 44u + 4u * j;
            aiW32(m, at, aiR32(m, at) & 0xffffff00u);
        }
}

void ai_8c0ae62c(AiMem *m){
    ai_8c0ae686(m, aiR32(m, SEGBASE), aiRS32(m, NSEG), 1);
    for (int32_t b = 0; b < aiRS16(m, NBRANCH) && !m->faults; b++) {
        uint32_t base = aiR32(m, BRANCHES + 4u * (uint32_t)b), s = base;
        int32_t n = 1;
        while (aiR32(m, s + 32u) == 0 && n <= AI_SPEED_MAX_SEGS && !m->faults) { s += 68u; n++; }
        ai_8c0ae686(m, base, n, 0);
    }
}

uint32_t ai_8c0766a4(AiMem *m, uint32_t segs, uint32_t body, int32_t len, int32_t count){
    int32_t entryLen = aiRS32(m, body);
    uint32_t data = body + 4u, stride = 36u + (uint32_t)entryLen * 4u;
    int32_t room = len - 4;
    uint32_t warn = entryLen != count ? AI_SPEED_COUNT_MISMATCH : 0;
    for (int32_t i = 0; i < aiRS32(m, NCARS) && !m->faults; i++) {
        uint32_t ident = aiR32(m, SPECS + aiR32(m, REC + (uint32_t)i * 0x28cu) * 0x1bcu + 8u);
        uint32_t entry = data, seen = 0;
        int found = 0;
        if (entryLen == count && 0 < room) {
            do {
                seen = entry;
                if (ai_8c095a28(m, entry, ident) == 0) { found = 1; break; }
                entry += stride;
            } while ((int32_t)(entry - data) < room && !m->faults);
        }
        if (found || seen) {
            uint32_t src = (found ? entry : seen) + 36u;
            if (!found) warn |= AI_SPEED_NO_IDENT;
            for (int32_t k = 0; k < count && !m->faults; k++)
                aiW32(m, segs + 68u * (uint32_t)k + 44u + 4u * (uint32_t)i, aiR32(m, src + 4u * (uint32_t)k));
        } else {
            warn |= AI_SPEED_NO_ENTRY;
            for (int32_t k = 0; k < count && !m->faults; k++)
                aiW32(m, segs + 68u * (uint32_t)k + 44u + 4u * (uint32_t)i, 0x40400000u);  /* 3.0, tag bits 0 */
        }
    }
    return warn;
}

int32_t ai_8c076864(AiMem *m, uint32_t data, uint32_t *warn){
    if (aiR32(m, data) == 0) return 0;
    int32_t n = aiRS32(m, data + 4), r;
    uint32_t cur = data + 8u;
    for (r = 0; r < n && !m->faults; r++) {
        uint32_t group = aiR16(m, cur), index = aiR16(m, cur + 2), segs;
        int32_t count;
        cur += 4;
        if (group == 0) {
            segs = aiR32(m, SEGBASE);
            count = aiRS32(m, NSEG);
        } else {
            uint32_t j = JUNCTIONS + (group - 1u) * 48u;
            segs = aiR32(m, j + (index - 1u) * 4u);
            count = (int32_t)(aiR32(m, j + 44u) - segs) / 68 + 1;    /* 0x8c0987d4: signed divide */
        }
        int32_t size = aiRS32(m, cur);
        if (segs != 0 && size > 4) {
            uint32_t w = ai_8c0766a4(m, segs, cur + 4u, size - 4, count);
            if (warn) *warn |= w;
        }
        ai_8c0ae9a2(m);
        cur += (uint32_t)size;
        ai_8c0ae62c(m);
    }
    return r;
}
