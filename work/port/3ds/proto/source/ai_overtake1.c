/* Port of 0x8c09fe14 and 0x8c09ffca (SH-4 disassembly of MSR.BIN). Float operation order and
 * comparison direction follow the original. 0x8c09fe3e is not a function: it is an instruction
 * inside 0x8c09fe14 (the "bsr" to it at 0x8c0a003a is the literal -0.5f). */
#include "ai_overtake1.h"
#include "ai_obsB.h"
#include "ai_avoid.h"
#include "ai_line.h"
#include "ai_geom.h"
#include "aidriver_math.h"

#define G_ORDER    0x8c548994u /* u32 [1..n] of AI block addresses */
#define G_LAPLEN   0x8c548a2cu
#define G_PROBE    0x8c548a88u /* float, written 0 then read back */
#define G_REAR     0x8c548a90u /* float, rear search distance */
#define G_CARCOUNT 0x8c1860f8u
#define G_CAR0     0x8c51f79cu /* car record 0 */
#define G_ERRNO    0x8c545754u

/* Hand the runtime library's errno (written by the retail maths wrappers) to retail memory. */
static float fm(AiMem *m, float (*f)(float), float x) {
    aiMsrErrno = 0; float v = f(x);
    if (aiMsrErrno) aiW32(m, G_ERRNO, (uint32_t)aiMsrErrno);
    return v;
}
static float mod4096(AiMem *m, float x) {
    aiMsrErrno = 0; float v = aiMsrFmod(x, 4096.0f);
    if (aiMsrErrno) aiW32(m, G_ERRNO, (uint32_t)aiMsrErrno);
    return v;
}
static uint32_t orderCar(AiMem *m, int32_t k) { return aiR32(m, G_ORDER + 4u * (uint32_t)k); }
/* x->0x38 - y->0x38, plus one lap when negative */
static float gapTo(AiMem *m, uint32_t x, uint32_t y) {
    float d = aiRF(m, x + 0x38); d = d - aiRF(m, y + 0x38);
    if (0.0f > d) d = d + aiRF(m, G_LAPLEN);
    return d;
}

void ai_8c09fe14(AiMem *m, uint32_t a, uint32_t b, float gap, float fr11in) {
    if (a == b) return;
    if (!(aiRF(m, a + 0xf4) > gap)) return;
    float d = aiRF(m, a + 0x3c); d = d - aiRF(m, b + 0x3c);
    if (0.0f > d) d = -d;
    if (!(5.0f > d)) return;
    float lane;
    float bl = aiRF(m, b + 0x3c);
    if (aiRF(m, a + 0x3c) > bl) lane = aiRF(m, b + 0x3c) + 5.0f;
    else lane = aiRF(m, b + 0x3c) + -5.0f;
    if (ai_8c09fd66(m, a, b) == 0) return;
    if (ai_8c0a1d4c(m, (uint32_t)aiRS8(m, a + 0x12a), lane, fr11in) == 0) return;
    aiWF(m, a + 0xd8, lane);
    aiWF(m, a + 0xdc, 10.0f);
    ai_8c0a18e8(m, a, lane);          /* retail callee reads our fr15 = lane */
    ai_8c0a0cda(m, a);                /* tail call */
}

/* Cars ahead while 120 > gap, simple lateral-overlap test (A+0x123 == 0 and A+0x12d != 0).
 * Returns 1 to go on to the rear scan, 0 to go on to the next car. */
static int scanSimple(AiMem *m, uint32_t A, uint32_t B, int32_t j, float gap) {
    int32_t seen = 1;
    while (120.0f > gap && seen < aiRS32(m, G_CARCOUNT)) {
        float lo = aiRF(m, B + 0x3c), hi = lo;
        float al = aiRF(m, A + 0x3c);
        float w = (float)(int16_t)ai_8c09fca4(m, A, B);
        lo = lo - w;
        hi = hi + w;
        if (al > lo && hi > al) {
            if (aiR8(m, A + 0x124) == 0) {
                aiW8(m, A + 0x124, 1);
                aiW32(m, A + 0x0c, B);
                aiWF(m, A + 0xe4, w);
                aiWF(m, A + 0xe8, gap);
                if (aiRF(m, aiR32(m, A + 0x0c) + 0x7c) == 0.0f) return 0;
            } else if (aiRF(m, B + 0x7c) == 0.0f) {
                ai_8c09fcf8(m, A, B, gap, w);
                if (20.0f > aiRF(m, A + 0xe8)) return 0;
            }
        }
        j = (j == 1) ? aiRS32(m, G_CARCOUNT) : j - 1;
        B = orderCar(m, j);
        seen++;
        gap = gapTo(m, B, A);
        if (m->faults) return 0; /* port only: stop on bad memory */
    }
    return 1;
}

/* Cars ahead while 120 > gap, using the corridor along A's heading (0x8c0a01f2..0x8c0a04fe). */
static int scanCorridor(AiMem *m, uint32_t A, uint32_t B, int32_t j, float gap) {
    float h;
    if (aiR8(m, A + 0x12d) != 0) h = aiRF(m, A + 0x78);
    else h = mod4096(m, aiRF(m, A + 0x78) + 2048.0f);
    float rad = aiMsr4096ToRad(h);

    /* corridor ends; only used inside the loop, which needs 120 > gap on entry */
    float x0 = 0.0f, x1 = 0.0f, z0 = 0.0f, z1 = 0.0f, dx = 0.0f, dz = 0.0f;
    if (120.0f > gap) {
        float s = 120.0f * fm(m, aiMsrSin, rad);
        float c = 120.0f * fm(m, aiMsrCos, rad);
        float ax = aiRF(m, A + 0x20);
        x0 = ax - s;
        x1 = ax + s;
        float az = aiRF(m, A + 0x28);
        z1 = az + c;
        z0 = az - c;
        dx = x1 - x0;
        dz = z1 - z0;
    }

    int32_t seen = 1;
    while (120.0f > gap && seen < aiRS32(m, G_CARCOUNT)) {
        float len = 0.0f;
        float bspd = aiRF(m, B + 0x10) / 4.0f;
        if (aiRF(m, B + 0x7c) > bspd) aiWF(m, G_PROBE, aiRF(m, A + 0x18));
        else aiWF(m, G_PROBE, aiRF(m, A + 0x18));
        aiWF(m, G_PROBE, 0.0f);

        if (aiR8(m, A + 0x124) == 0) {
            float turn = aiRF(m, A + 0x78) - aiRF(m, B + 0x78);
            if (turn > 2048.0f) turn = turn - 4096.0f;
            else if (-2048.0f > turn) turn = turn + 4096.0f;
            if (0.0f > turn) turn = -turn;
            float sd = fm(m, aiMsrSin, aiMsr4096ToRad(turn));
            float t = sd * 2.0f;                 /* fmac fr0=2, fr3, fr2 */
            len = t + aiRF(m, G_PROBE);
            len = len + 2.0f;
            float rh = aiMsr4096ToRad(aiRF(m, A + 0x78));
            float ox = len * fm(m, aiMsrCos, rh);
            ox = -ox;
            float oz = len * fm(m, aiMsrSin, rh);

            float p = ox + x0;  p = p * (z0 - oz);
            float q = z1 - oz;  q = q * (ox + x1);
            float pq = p - q;
            float rr = x0 - ox; rr = rr * (oz + z0);
            float s = oz + z1;  s = s * (x1 - ox);
            float rs = rr - s;
            float u = dz * aiRF(m, B + 0x20);
            float v = aiRF(m, B + 0x28) * dx;    /* fmac fr0, fr2, fr3 */
            u = v + u;
            float side1 = u + pq;
            float side2 = u + rs;
            if (side1 > 0.0f && 0.0f > side2) {
                float al = aiRF(m, A + 0x3c);
                float tgt = aiRF(m, A + 0xd8);
                int hit = 0;
                if (tgt > al) {
                    float e = aiRF(m, A + 0xd8) + 3.0f;
                    hit = e > aiRF(m, B + 0x3c);
                } else if (aiRF(m, A + 0x3c) > aiRF(m, A + 0xd8)) {
                    float e = aiRF(m, A + 0xd8) + -3.0f;
                    hit = aiRF(m, B + 0x3c) > e;
                }
                if (hit) {
                    aiW8(m, A + 0x124, 1);
                    aiW32(m, A + 0x0c, B);
                    aiWF(m, A + 0xe4, len);
                    aiWF(m, A + 0xe8, gap);
                }
            }
        } else {
            float d;
            if (aiRF(m, A + 0xd8) > aiRF(m, B + 0x48)) {
                float ref = aiRF(m, B + 0x48);
                d = aiRF(m, B + 0x3c) - ref;
            } else {
                float ref;
                if (aiRF(m, B + 0x4c) > aiRF(m, A + 0xd8)) ref = aiRF(m, B + 0x4c);
                else ref = aiRF(m, A + 0xd8);
                d = aiRF(m, B + 0x3c) - ref;
            }
            if (0.0f > d) d = -d;
            if (aiRF(m, B + 0xec) > d) {
                float v = aiRF(m, B + 0x10) / 4.0f;
                if (v > aiRF(m, B + 0x7c)) {
                    ai_8c09fcf8(m, A, B, gap, aiRF(m, B + 0xec));
                    return 0;
                }
            }
        }

        j = (j == 1) ? aiRS32(m, G_CARCOUNT) : j - 1;
        seen++;
        B = orderCar(m, j);
        gap = gapTo(m, B, A);
        if (m->faults) return 0; /* port only */
    }
    return 1;
}

/* Cars behind (0x8c0a0168..0x8c0a01ee and 0x8c0a0502..). */
static void behind(AiMem *m, uint32_t A, int32_t i, float fr11in) {
    int32_t k = (i == aiRS32(m, G_CARCOUNT)) ? 1 : i + 1;
    uint32_t B = orderCar(m, k);
    float gap = gapTo(m, A, B);
    ai_8c09fe14(m, A, B, gap, fr11in);
}

void ai_8c09ffca(AiMem *m, float fr11in) {
    for (int32_t i = 1; !(i > aiRS32(m, G_CARCOUNT)); i++) {
        if (m->faults) return; /* port only */
        int32_t n = aiRS32(m, G_CARCOUNT), live = 0;
        uint32_t A = orderCar(m, i);
        /* retail tests car record 0 every time round */
        for (int32_t c = 0; c < n; c++)
            if (aiR32(m, G_CAR0 + 0x418) != 2) live++;
        if (live == 1) return;
        aiW8(m, A + 0x124, 0);
        aiW8(m, A + 0x126, 0);

        int32_t j = (i == 1) ? aiRS32(m, G_CARCOUNT) : i - 1;
        uint32_t B = orderCar(m, j);
        float gap = gapTo(m, B, A);
        ai_8c09fe14(m, A, B, gap, fr11in);

        if (aiR8(m, A + 0x123) == 0 && aiR8(m, A + 0x12d) != 0) {
            if (!scanSimple(m, A, B, j, gap)) continue;

            /* look back for a car within *G_REAR */
            int32_t k = (i == aiRS32(m, G_CARCOUNT)) ? 1 : i + 1;
            uint32_t R = orderCar(m, k);
            float back = gapTo(m, A, R);
            ai_8c09fe14(m, A, R, back, fr11in);
            int32_t seen = 1;
            while (aiRF(m, G_REAR) > back && seen < aiRS32(m, G_CARCOUNT)) {
                if (aiR8(m, A + 0x124) == 0) {
                    aiW8(m, A + 0x126, 1);
                    aiW32(m, A + 0x0c, R);
                    aiWF(m, A + 0xe8, back);
                    break;
                }
                k = (k == aiRS32(m, G_CARCOUNT)) ? 1 : k + 1;
                R = orderCar(m, k);
                back = gapTo(m, A, R);
                seen++;
                if (m->faults) return; /* port only */
            }
        } else {
            if (!scanCorridor(m, A, B, j, gap)) continue;
            behind(m, A, i, fr11in);
        }
    }
}
