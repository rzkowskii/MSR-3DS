/* Port of 0x8c0a1d4c, 2384, 2388, 25d8, 28c6, 2a90, 2be0, 3060, 30c8 (SH-4 disassembly of
 * MSR.BIN). Float operation order and comparison direction follow the original. */
#include "ai_avoid.h"
#include "aidriver_math.h"

#define G_SEGCOUNT 0x8c5489ccu
#define G_SEGBASE  0x8c5489d0u
#define G_ORDER    0x8c548994u /* u32 [1..n] of AI block addresses */
#define G_LAPLEN   0x8c548a2cu
#define G_MARGIN   0x8c548a30u
#define G_RANGE    0x8c548a80u
#define G_CARCOUNT 0x8c1860f8u
#define G_ERRNO    0x8c545754u
#define G_DRVSCALE 0x8c1a2b28u /* driver record +0x44, stride 0x28c */

static inline float absf_(float v) { return (0.0f > v) ? -v : v; }
static inline float wrapPos(float d, float L) { if (0.0f > d) d = d + L; return d; }
static inline float wrapHalf(float d) {
    if (d > 2048.0f) d = d - 4096.0f; else if (-2048.0f > d) d = d + 4096.0f;
    return d;
}
static inline uint32_t car(AiMem *m, int32_t k) { return aiR32(m, G_ORDER + 4u * (uint32_t)k); }

uint32_t ai_8c0a1d4c(AiMem *m, uint32_t i, float lane, float fr11in) {
    uint32_t A = car(m, (int32_t)i), B;
    if (aiR8(m, A + 0x133) != 0) return 0;
    int32_t N = aiRS32(m, G_CARCOUNT), r7, r12;
    float L, R, g30, d, w, x, fr10, fr11 = fr11in;

    /* part 1: cars behind in the order, asking for room beside them */
    r7 = ((int32_t)i == 1) ? N : (int32_t)i - 1;
    B = car(m, r7);
    fr10 = aiRF(m, B + 0x38) - aiRF(m, A + 0x38);
    L = aiRF(m, G_LAPLEN);
    fr10 = wrapPos(fr10, L);
    R = aiRF(m, G_RANGE);
    g30 = aiRF(m, G_MARGIN);
    r12 = 1;
    if (!(fr10 > R)) {
        while (r12 < N) {
            B = car(m, r7);
            float b3c = aiRF(m, B + 0x3c);
            fr11 = absf_(b3c - lane);
            x = absf_(b3c - aiRF(m, A + 0x3c));
            w = aiRF(m, B + 0xec) / 2.0f; w = w + g30;
            fr10 = w + 1.3f;
            if (!(x > fr10)) {
                if (0.2f > aiRF(m, B + 0x7c)) {
                    uint32_t edge = (lane > aiRF(m, A + 0xd8)) ? 0x48u : 0x4cu;
                    float e = aiRF(m, B + edge);
                    fr10 = absf_(aiRF(m, B + 0x3c) - e);
                    w = aiRF(m, B + 0xec) / 2.0f; w = w + g30; w = w + 1.3f;
                    if (fr10 > w) break;
                    return 0;
                }
            } else if (!(fr11 > fr10) && 0.2f > aiRF(m, B + 0x7c)) {
                if (aiR8(m, A + 0x124) == 0) return 0;
                uint32_t P = aiR32(m, A + 0xc);
                if (0.2f > aiRF(m, P + 0x7c)) return 0;
                if (aiR8(m, aiR32(m, A + 0xc) + 0x120) != 0 && aiR8(m, B + 0x120) == 0) return 0;
                if (aiR8(m, P + 0x120) == 0 && aiR8(m, B + 0x120) == 0) {
                    fr11 = wrapPos(aiRF(m, P + 0x38) - aiRF(m, A + 0x38), L);
                    fr10 = wrapPos(aiRF(m, B + 0x38) - aiRF(m, A + 0x38), L);
                    if (fr11 > fr10) return 0;
                }
            }
            r7 = (r7 == 1) ? N : r7 - 1;
            r12++;
            fr10 = wrapPos(aiRF(m, car(m, r7) + 0x38) - aiRF(m, A + 0x38), L);
            if (fr10 > R) break;
        }
    }

    /* part 2: the same cars, would the move cross them */
    r7 = ((int32_t)i == 1) ? N : (int32_t)i - 1;
    d = wrapPos(aiRF(m, car(m, r7) + 0x38) - aiRF(m, A + 0x38), L);
    r12 = 1;
    if (!(d > R)) {
        while (r12 < N) {
            B = car(m, r7);
            float a3c = aiRF(m, A + 0x3c);
            if (lane > a3c) {
                fr11 = a3c;
                w = lane + aiRF(m, B + 0xec) / 2.0f; w = w + g30;
                fr10 = w + 1.3f;
            } else if (a3c > lane) {
                fr10 = a3c;
                w = lane - aiRF(m, B + 0xec) / 2.0f; w = w - g30;
                fr11 = w + -100.3f;                 /* literal 0x8c0a2048 = 0xc2c8999a */
            }
            float S = aiRF(m, B + 0x3c);
            if (aiR8(m, B + 0x120) == 0 && 0.2f > aiRF(m, B + 0x7c)) {
                float e = aiRF(m, B + 0x48) + -1.0f;
                if (aiRF(m, B + 0x3c) > e) S = e;
                else {
                    e = aiRF(m, B + 0x4c) + 1.0f;
                    if (e > aiRF(m, B + 0x3c)) S = e;
                }
            }
            if (S > fr11 && fr10 > aiRF(m, B + 0x3c)) {
                if (4.0f > d && aiR8(m, B + 0x127) == 0) return 0;
                if (aiR8(m, A + 0x124) != 0 && 0.2f > aiRF(m, aiR32(m, A + 0xc) + 0x7c)) {
                    if (!(0.2f > aiRF(m, B + 0x7c))) break;
                    uint32_t P = aiR32(m, A + 0xc);
                    if (aiR8(m, B + 0x120) != 0 && aiR8(m, P + 0x120) == 0) break;
                    if (aiR8(m, B + 0x120) == 0 && aiR8(m, P + 0x120) != 0) return 0;
                    float p = wrapPos(aiRF(m, P + 0x38) - aiRF(m, A + 0x38), L);
                    float dv = aiRF(m, A + 0x7c) - aiRF(m, P + 0x7c);
                    if (!(dv > 0.0f)) break;
                    p = p * 4096.0f;
                    float ta = p / dv;
                    float q = wrapPos(aiRF(m, B + 0x38) - aiRF(m, A + 0x38), L);
                    float dvb = aiRF(m, A + 0x7c) - aiRF(m, B + 0x7c);
                    if (!(dvb > 0.0f)) break;
                    q = q * 4096.0f;
                    float tb = q / dvb;
                    if (ta > tb) return 0;
                    break;
                } else {
                    if (0.2f > aiRF(m, B + 0x7c)) return 0;
                    if (!(30.0f > d)) break;
                    if (aiR8(m, A + 0x124) == 0) break;
                    uint32_t P = aiR32(m, A + 0xc);
                    if (!(aiRF(m, P + 0x7c) > aiRF(m, B + 0x7c))) break;
                    float p = wrapPos(aiRF(m, P + 0x38) - aiRF(m, A + 0x38), L);
                    float dv = aiRF(m, A + 0x7c) - aiRF(m, P + 0x7c);
                    if (!(dv > 0.0f)) return 0;
                    float ta = p / dv;
                    float q = wrapPos(aiRF(m, B + 0x38) - aiRF(m, A + 0x38), L);
                    float dvb = aiRF(m, A + 0x7c) - aiRF(m, B + 0x7c);
                    if (!(dvb > 0.0f)) break;
                    float tb = q / dvb;
                    if (ta > tb) return 0;
                    break;
                }
            }
            r7 = (r7 == 1) ? N : r7 - 1;
            r12++;
            d = wrapPos(aiRF(m, car(m, r7) + 0x38) - aiRF(m, A + 0x38), L);
            if (d > R) break;
        }
    }

    /* part 3: cars ahead in the order */
    r7 = ((int32_t)i == N) ? 1 : (int32_t)i + 1;
    d = wrapPos(aiRF(m, A + 0x38) - aiRF(m, car(m, r7) + 0x38), L);
    r12 = 1;
    if (d > 20.0f) return 1;
    while (r12 < N) {
        B = car(m, r7);
        float a3c = aiRF(m, A + 0x3c);
        if (lane > a3c) {
            fr11 = a3c;
            w = lane + aiRF(m, B + 0xec) / 2.0f; w = w + g30;
            fr10 = w + 1.3f;
        } else if (a3c > lane) {
            fr10 = a3c;
            w = lane - aiRF(m, B + 0xec) / 2.0f; w = w - g30;
            fr11 = w + -1.3f;
        }
        float S = aiRF(m, B + 0x3c);
        if (S > fr11 && fr10 > S) {
            if (aiR8(m, A + 0x124) != 0 && 0.2f > aiRF(m, aiR32(m, A + 0xc) + 0x7c)) {
                if (aiR8(m, B + 0x120) != 0) return 1;
                if (!(6.0f > d)) return 1;
                if (aiR8(m, A + 0x127) != 0) return 1;
                return 0;
            }
            if (!(3.0f > d)) return 1;
            return 0;
        }
        r12++;
        r7 = (r7 == N) ? 1 : r7 + 1;
        d = wrapPos(aiRF(m, A + 0x38) - aiRF(m, car(m, r7) + 0x38), L);
        if (d > 20.0f) return 1;
    }
    return 1;
}

void ai_8c0a2384(AiMem *m) { (void)m; }

void ai_8c0a2388(AiMem *m, uint32_t A, float lane) {
    aiW32(m, A + 0xb4, aiR32(m, G_LAPLEN - 4u)); /* 0x8c548a28 */
    aiW8(m, A + 0x123, 1);
    aiWF(m, A + 0xd8, lane);
    uint32_t seg = aiR32(m, A + 4);
    float v = aiRF(m, A + 0xd8);
    v = v - aiRF(m, seg + 0x10);
    aiWF(m, A + 0xd8, v);
    aiWF(m, A + 0xdc, 10.0f);
    aiW8(m, A + 0x134, 0);
}

/* The next segment as 0x8c0a25d8 and 0x8c0a2a90 step it: main-line records go to the next one
 * (wrapping); a record outside the main line with +0x20 set follows that pointer. */
static uint32_t nextSeg(AiMem *m, uint32_t s, uint32_t base, int32_t count) {
    uint32_t last = base + (uint32_t)(count - 1) * 68u;
    if (aiR32(m, s + 0x20) != 0 && !(s >= base && !(s > last)))
        return aiR32(m, aiR32(m, s + 0x20));
    return (s == last) ? base : s + 68u;
}

uint32_t ai_8c0a25d8(AiMem *m, uint32_t A, float dist) {
    uint32_t next = aiR32(m, A + 4), cur = next; /* r6, r5 */
    float h = aiRF(m, cur + 0x1c) - aiRF(m, A + 0x78);
    h = wrapHalf(h);
    if (absf_(h) > 100.0f) return 0;
    float prevHeading = aiRF(m, A + 0x78);
    float step = aiRF(m, aiR32(m, A + 4) + 0xc) - aiRF(m, A + 0x38);
    float L = aiRF(m, G_LAPLEN);
    step = wrapPos(step, L);
    float sum = step;
    int32_t n = 0;
    while (dist > sum) {
        if (!(n < aiRS32(m, G_SEGCOUNT) - 1)) break;
        float dh = aiRF(m, cur + 0x1c) - prevHeading;
        dh = wrapHalf(dh);
        if (absf_(dh) > 50.0f) return 0;
        uint32_t s = next;
        prevHeading = aiRF(m, cur + 0x1c);
        cur = next;
        next = nextSeg(m, s, aiR32(m, G_SEGBASE), aiRS32(m, G_SEGCOUNT));
        sum = sum + step; /* the previous step is added again before the new one */
        step = aiRF(m, next + 0xc) - aiRF(m, cur + 0xc);
        n++;
        step = wrapPos(step, L);
        sum = sum + step;
    }
    return 1;
}

void ai_8c0a28c6(AiMem *m, uint32_t A) {
    if (0.1f > aiRF(m, A + 0x7c)) return;
    uint32_t P = aiR32(m, A + 0xc);
    float v;
    if (aiR8(m, P + 0x120) == 0) {
        float d = aiRF(m, P + 0xd0) - aiRF(m, P + 0x78);
        d = absf_(wrapHalf(d));
        float rad = aiMsr4096ToRad(d);
        float spd = aiRF(m, aiR32(m, A + 0xc) + 0x7c);
        aiMsrErrno = 0;
        float c = aiMsrCos(rad);
        if (aiMsrErrno) aiW32(m, G_ERRNO, (uint32_t)aiMsrErrno);
        v = spd * c;
    } else if (aiR8(m, P + 0x12d) != 0) {
        v = aiRF(m, aiR32(m, A + 0xc) + 0x7c);
    } else {
        v = -aiRF(m, aiR32(m, A + 0xc) + 0x7c);
    }
    float closing = aiRF(m, A + 0x7c) - v;
    if (0.0f > closing) closing = 0.0f;
    P = aiR32(m, A + 0xc);
    float gap = aiRF(m, P + 0x38) - aiRF(m, A + 0x38);
    if (0.0f > gap) gap = gap + aiRF(m, G_LAPLEN);
    if (2.0f > gap) return;
    float dist;
    if (aiR8(m, A + 0x123) == 0 || gap > 50.0f) {
        dist = aiRF(m, A + 0xe8);
    } else {
        P = aiR32(m, A + 0xc);
        float dx = aiRF(m, A + 0x20) - aiRF(m, P + 0x20);
        float dz = aiRF(m, A + 0x28) - aiRF(m, P + 0x28);
        float dy = aiRF(m, A + 0x24) - aiRF(m, P + 0x24);
        float s = dz * dz;
        float t = dx * dx; s = t + s;  /* fmac fr0,fr7,fr3 */
        t = dy * dy; s = t + s;        /* fmac fr0,fr9,fr3 */
        dist = aiMsrSqrt(s);
    }
    float t = (closing == 0.0f) ? 500.0f : dist / closing;
    if (60.0f > t) {
        if (10.0f > t) {
            aiWF(m, A + 0x90, 0.0f);
            float b = aiRF(m, A + 0x98);
            b = b + 0.1f;
            aiWF(m, A + 0x9c, b);
            if (aiRF(m, A + 0x9c) > 1.0f) aiWF(m, A + 0x9c, 1.0f);
        } else {
            float thr = aiRF(m, A + 0x94);
            thr = thr + -0.1f;
            aiWF(m, A + 0x90, thr);
            if (0.0f > aiRF(m, A + 0x90)) aiWF(m, A + 0x90, 0.0f);
        }
        aiW8(m, A + 0x125, 1);
    }
    /* t >= 60: the original compares A+0xf0 with dist (and A+0x7c with 0.5) and writes nothing */
}

float ai_8c0a2a90(AiMem *m, uint32_t A, uint32_t dir, float dist, float fr5in) {
    float lim = fr5in;
    if (dir == 1u) lim = aiRF(m, aiR32(m, A + 4) + 0x18);
    else if (dir == 0xffffffffu) lim = aiRF(m, aiR32(m, A + 4) + 0x14);
    int32_t count = aiRS32(m, G_SEGCOUNT);
    uint32_t base = aiR32(m, G_SEGBASE);
    uint32_t s = nextSeg(m, aiR32(m, A + 4), base, count);
    float run = 0.0f;
    int32_t n = 1;
    while (dist > run && n < count - 1) {
        if (dir == 1u) {
            float e = aiRF(m, s + 0x18);
            if (e > lim) lim = e;
        } else if (dir == 0xffffffffu) {
            float e = aiRF(m, s + 0x14);
            if (lim > e) lim = e;
        }
        s = nextSeg(m, s, base, count);
        run = aiRF(m, s + 0xc) - aiRF(m, A + 0x38);
        n++;
        if (0.0f > run) run = run + aiRF(m, G_LAPLEN);
    }
    lim = lim - aiRF(m, aiR32(m, A + 4) + 0x10);
    if (dir == 1u) {
        if (0.3f > aiRF(m, A + 0x7c)) lim = lim - 1.0f;
        float c = aiRF(m, aiR32(m, A + 4) + 0x10);
        if (lim > c) lim = c;
    } else if (dir == 0xffffffffu) {
        if (0.3f > aiRF(m, A + 0x7c)) lim = lim + 1.0f;
        float c = aiRF(m, aiR32(m, A + 4) + 0x10);
        if (c > lim) lim = c;
    }
    return lim;
}

void ai_8c0a2be0(AiMem *m) { (void)m; }

uint32_t ai_8c0a3060(AiMem *m, uint32_t A) {
    /* the original also range-tests A+0x78 - A+0xd0 against +-2048 and discards the result */
    float d = aiRF(m, A + 0xd8) - aiRF(m, A + 0x3c);
    d = absf_(d);
    return 0.1f > d;
}

/* 0x8c09d9d4(seg, car): lane word of the segment times the driver scale (FPSCR.DN = 1). */
static float ai_8c09d9d4(AiMem *m, uint32_t seg, int32_t carIdx) {
    float a = aiDn(aiRF(m, seg + 0x2c + 4u * (uint32_t)carIdx));
    float b = aiDn(aiRF(m, G_DRVSCALE + (uint32_t)carIdx * 0x28cu));
    return aiDn(a * b);
}

uint32_t ai_8c0a30c8(AiMem *m, uint32_t A) {
    if (aiR32(m, A + 4) == 0) return 0;
    uint32_t P = aiR32(m, A + 0xc);
    int32_t k = aiRS16(m, aiR32(m, A + 4) + 0x28);
    int32_t end = aiRS16(m, aiR32(m, P + 4) + 0x28);
    while (k != end) {
        uint32_t seg = aiR32(m, G_SEGBASE) + (uint32_t)k * 68u;
        if ((aiR32(m, seg) & 3u) != 2u) {
            float lane = ai_8c09d9d4(m, seg, aiRS8(m, A + 0x121));
            if (0.5f > lane) return 0;
        }
        if (k == aiRS32(m, G_SEGCOUNT) - 1) k = 0; else k++;
        end = aiRS16(m, aiR32(m, aiR32(m, A + 0xc) + 4) + 0x28);
    }
    return 1;
}
