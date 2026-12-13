/* Port of 0x8c0a2c90 and 0x8c0a3154 (incl. 317c / 3312 / 3314, which are inside 3154) from the
 * SH-4 disassembly of MSR.BIN. Float operation order and comparison direction follow it. */
#include "ai_avoidTop.h"
#include "ai_avoid.h"

#define G_ORDER    0x8c548994u /* u32 [1..n] of AI block addresses */
#define G_LAPLEN   0x8c548a2cu
#define G_MARGIN   0x8c548a30u
#define G_RANGE    0x8c548a80u
#define G_CARCOUNT 0x8c1860f8u

static inline float absf_(float v) { return (0.0f > v) ? -v : v; }

/* fr11 as ai_8c0a1d4c leaves it, for the next call of it. Replays only the reads of 1d4c's last
 * walk (cars ahead). Exact when no car behind is within range, or when the call returned 1 and
 * that walk visited a car. Otherwise the incoming value is kept (see notes/avoidTop.md). */
static float fr11After(AiMem *m, uint32_t i, float lane, uint32_t ok, float fr11) {
    uint32_t A = aiR32(m, G_ORDER + 4u * i);
    if (aiR8(m, A + 0x133) != 0) return fr11;
    int32_t N = aiRS32(m, G_CARCOUNT);
    int32_t k = ((int32_t)i == 1) ? N : (int32_t)i - 1;
    float L = aiRF(m, G_LAPLEN);
    float d = aiRF(m, aiR32(m, G_ORDER + 4u * (uint32_t)k) + 0x38) - aiRF(m, A + 0x38);
    if (0.0f > d) d = d + L;
    if (N > 1 && !(d > aiRF(m, G_RANGE)) && !ok) return fr11;
    k = ((int32_t)i == N) ? 1 : (int32_t)i + 1;
    for (int32_t n = 1;; n++) {
        uint32_t B = aiR32(m, G_ORDER + 4u * (uint32_t)k);
        d = aiRF(m, A + 0x38) - aiRF(m, B + 0x38);
        if (0.0f > d) d = d + L;
        if (d > 20.0f || !(n < N)) break;
        float a3c = aiRF(m, A + 0x3c), hi;
        if (lane > a3c) {
            fr11 = a3c;
            hi = lane + aiRF(m, B + 0xec) / 2.0f; hi = hi + aiRF(m, G_MARGIN); hi = hi + 1.3f;
        } else if (a3c > lane) {
            float w = lane - aiRF(m, B + 0xec) / 2.0f; w = w - aiRF(m, G_MARGIN);
            hi = a3c; fr11 = w + -1.3f;
        } else break; /* this walk does not write fr11 */
        float S = aiRF(m, B + 0x3c);
        if (S > fr11 && hi > S) break;
        k = (k == N) ? 1 : k + 1;
    }
    return fr11;
}

/* jsr 0x8c0a1d4c with the slot taken from A+0x12a */
static uint32_t laneFree(AiMem *m, uint32_t A, float lane, float *fr11) {
    uint32_t i = (uint32_t)aiRS8(m, A + 0x12a);
    uint32_t ok = ai_8c0a1d4c(m, i, lane, *fr11);
    *fr11 = fr11After(m, i, lane, ok, *fr11);
    return ok;
}

static int tryLane(AiMem *m, uint32_t A, float lane, float *fr11) {
    if (!laneFree(m, A, lane, fr11)) return 0;
    ai_8c0a2388(m, A, lane);
    return 1;
}

static void overtake(AiMem *m, uint32_t A, uint32_t B, float *fr11) {
    float range = 10.0f; /* fr14 */
    if (0.15f > aiRF(m, B + 0x7c)) range = 5.0f;
    (void)range; /* passed in fr5 to 0x8c0a2388, which ignores it */
    float width = aiRF(m, A + 0xe4); /* fr15 */
    float margin = aiRF(m, G_MARGIN);
    float gap = aiRF(m, B + 0x38);
    width = width + margin;
    gap = gap - aiRF(m, A + 0x38);
    if (0.0f > gap) gap = gap + aiRF(m, G_LAPLEN);
    if (6.0f > gap) width = width + 2.0f;
    float lat = aiRF(m, A + 0x3c);
    lat = lat - aiRF(m, B + 0x3c);
    if (absf_(lat) > width) return;

    int32_t side = 0; /* r12 */
    if (aiR8(m, A + 0x124) != 0 && 0.3f > aiRF(m, aiR32(m, A + 0xc) + 0x7c)) {
        uint32_t P = aiR32(m, A + 0xc);
        uint32_t seg = aiR32(m, P + 4);
        float s10 = aiRF(m, seg + 0x10);
        float v = aiRF(m, P + 0x3c);
        v = v - s10;
        float lo = v - aiRF(m, seg + 0x14);
        lo = absf_(lo);
        v = v - aiRF(m, seg + 0x18);
        v = absf_(v);
        if (width > lo && v > width) side = 1;
        else if (width > v && lo > width) side = -1;
    }
    int32_t dir; /* r11 */
    if (side == 0) dir = (aiRF(m, A + 0x3c) > aiRF(m, B + 0x3c)) ? -1 : 1;
    else dir = (side == -1) ? -1 : 1;

    float look = 40.0f; /* fr12 */
    if (aiR8(m, A + 0x124) != 0 && 0.3f > aiRF(m, aiR32(m, A + 0xc) + 0x7c))
        look = aiRF(m, A + 0xe8);
    float limit = ai_8c0a2a90(m, A, (uint32_t)dir, look, 0.0f); /* fr13; dir is +-1 */
    float shift = (float)dir;
    shift = shift * width;

    if (side != 0) {
        float lane = aiRF(m, B + 0x3c);
        lane = lane - shift;
        tryLane(m, A, lane, fr11);
        return;
    }
    float diff = limit - aiRF(m, B + 0x3c);
    diff = absf_(diff);
    int32_t other = -dir; /* r12 */
    if (diff > width) { /* room on the preferred side: try it first */
        float lane = aiRF(m, B + 0x3c);
        lane = lane - shift;
        if (tryLane(m, A, lane, fr11)) return;
        float alt = ai_8c0a2a90(m, A, (uint32_t)other, look, 0.0f);
        float ad = alt - aiRF(m, B + 0x3c);
        ad = absf_(ad);
        if (ad > width) {
            float t = (float)other;
            t = t * width;
            alt = aiRF(m, B + 0x3c) - t;
        }
        tryLane(m, A, alt, fr11);
        return;
    }
    float alt = ai_8c0a2a90(m, A, (uint32_t)other, look, 0.0f); /* fr12 */
    float ad = aiRF(m, B + 0x3c) - alt;
    ad = absf_(ad);
    if (ad > width) {
        float t = (float)other;
        t = t * width;
        alt = aiRF(m, B + 0x3c) - t;
    }
    if (ad > diff) {
        if (tryLane(m, A, alt, fr11)) return;
        tryLane(m, A, limit, fr11);
    } else {
        if (tryLane(m, A, limit, fr11)) return;
        tryLane(m, A, alt, fr11);
    }
}

void ai_8c0a2c90(AiMem *m, uint32_t A, uint32_t B, float fr11in) {
    float fr11 = fr11in;
    overtake(m, A, B, &fr11);
}

static inline uint32_t order(AiMem *m, int32_t k) { return aiR32(m, G_ORDER + 4u * (uint32_t)k); }

void ai_8c0a3154(AiMem *m, float fr11in) {
    float fr11 = fr11in;
    for (int32_t i = 1; !(i > aiRS32(m, G_CARCOUNT)); i++) {
        uint32_t A = order(m, i);
        aiW8(m, A + 0x125, 0);
        if (aiR8(m, A + 0x120) == 0) continue;
        if (aiRS32(m, G_CARCOUNT) == 1) continue;
        int32_t N = aiRS32(m, G_CARCOUNT);
        int32_t nx = (i < N) ? i + 1 : 1; /* r8 */
        float behind = aiRF(m, A + 0x38); /* fr15 */
        behind = behind - aiRF(m, order(m, nx) + 0x38);
        float L = aiRF(m, G_LAPLEN);
        if (0.0f > behind) behind = behind + L;

        int32_t k = (i > 1) ? i - 1 : N, n = 1; /* r4, r5 */
        uint32_t seg = aiR32(m, A + 4);
        float s10 = aiRF(m, seg + 0x10);
        float hi = s10 + aiRF(m, A + 0x48);
        float lo = s10 + aiRF(m, A + 0x4c);
        /* first car ahead in the order whose lateral lies inside A's window */
        for (;;) {
            float b = aiRF(m, order(m, k) + 0x3c);
            if (!(b > hi || lo > b)) break;
            if (n >= aiRS32(m, G_CARCOUNT) - 1) break;
            n++;
            k = (k > 1) ? k - 1 : N;
        }
        float ahead = aiRF(m, order(m, k) + 0x38); /* fr14 */
        ahead = ahead - aiRF(m, A + 0x38);
        if (0.0f > ahead) ahead = ahead + L;

        if (aiR8(m, A + 0x124) != 0) {
            ai_8c0a28c6(m, A);
            if (aiR8(m, A + 0x124) != 0 && ai_8c0a30c8(m, A) != 0 &&
                (20.0f > ahead || 0.2f > aiRF(m, aiR32(m, A + 0xc) + 0x7c))) {
                float d = aiRF(m, A + 0x3c);
                d = d - aiRF(m, aiR32(m, A + 0xc) + 0x3c);
                if (absf_(d) > 3.0f) aiW8(m, A + 0x131, 0);
                overtake(m, A, order(m, k), &fr11);
                continue;
            }
        }
        /* retail's tail only reads memory and calls the empty 0x8c0a2be0 */
        if (aiR8(m, order(m, nx) + 0x120) == 0 && 30.0f > behind && behind > 12.0f) {
            if (ai_8c0a3060(m, A)) continue;
        }
        if (!(aiRF(m, A + 0xf8) > ahead)) continue;
        if (!ai_8c0a3060(m, A)) continue;
        ai_8c0a2be0(m);
    }
}
