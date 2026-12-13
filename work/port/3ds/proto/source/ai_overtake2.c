/* Retail 0x8c09f0ee. Float operation order follows the disassembly. The spNN locals are the
 * original's stack slots: they live across loop iterations (one car per iteration). */
#include "ai_overtake2.h"
#include "ai_obsA.h"
#include "ai_obsB.h"
#include "ai_obsC.h"
#include "ai_geom.h"
#include "aidriver_math.h"

#define CAR_COUNT 0x8c1860f8u
#define BLOCKS    0x8c5481fcu
#define BLOCK_SZ  0x144u
#define CARS      0x8c51f79cu
#define CAR_SZ    0x508u
#define SPL_COUNT 0x8c5489ccu
#define SPL_BASE  0x8c5489d0u
#define LAP_LEN   0x8c548a2cu
#define SEG_SZ    68u
#define DRVSCALE  0x8c1a2b28u /* float per driver, stride 0x28c */
#define HEIGHT_MODE 0x8c114928u
#define GAME_MODE 0x8c18611cu
#define GAME_SUB  0x8c186124u
#define LANE_CAP  0x8c548a94u
#define WALL_MIN  0x8c548a3cu
#define STARTED   0x8c53b384u /* read through 0x8c073ea0 */
#define RAND_SEED 0x8c114888u /* 0x8c02fc08 */
#define RB_SWITCH 0x8c1a3f40u

/* 0x8c09d9d4(seg, driver): segment lane word (+0x2c) times the driver scale, FPSCR.DN = 1. */
static float lane_8c09d9d4(AiMem *m, uint32_t seg, int32_t idx){
    float a = aiDn(aiRF(m, seg + 0x2c + 4u * (uint32_t)idx));
    float b = aiDn(aiRF(m, DRVSCALE + (uint32_t)idx * 0x28cu));
    return aiDn(a * b);
}

/* 0x8c02fc08: ANSI LCG */
static uint32_t rand_8c02fc08(AiMem *m){
    uint32_t s = aiR32(m, RAND_SEED) * 0x41c64e6du + 0x3039u;
    aiW32(m, RAND_SEED, s);
    return (s >> 16) & 0x7fffu;
}

/* Inline segment advance (same code as in 0x8c09d9ee). */
static uint32_t nextSeg(AiMem *m, uint32_t s){
    if (aiR32(m, s + 0x20) != 0) {
        if (s < aiR32(m, SPL_BASE) || s > (aiR32(m, SPL_COUNT) - 1u) * SEG_SZ + aiR32(m, SPL_BASE))
            return aiR32(m, aiR32(m, s + 0x20));
    }
    uint32_t base = aiR32(m, SPL_BASE);
    if (s == (aiR32(m, SPL_COUNT) - 1u) * SEG_SZ + base) return base;
    return s + SEG_SZ;
}

static uint32_t laneWord(AiMem *m, uint32_t car, uint32_t seg){
    return aiR32(m, seg + 0x2c + ((uint32_t)aiRS8(m, car + 0x121) << 2));
}

void ai_8c09f0ee(AiMem *m){
    uint8_t flag = 0;       /* sp0: first "line limits done", later the pedal flag */
    float sp4 = 0.0f;       /* speed limit */
    float sp8 = 0.0f;       /* ray distance */
    float sp20 = 0.0f;      /* distance to the limiting segment */
    float sp24 = 0.0f;      /* deceleration */
    float sp28 = 0.0f;      /* height difference / slope */
    float sp40 = 0.0f;      /* look-ahead; stale for a non-AI car (retail: stack contents) */
    float sp44 = 0.0f;
    float sp48 = 0.0f;      /* speed squared */
    int32_t sp32, sp36;
    uint32_t sp52 = 0;      /* index of the limiting segment */
    uint32_t faults = m->faults;

    for (int32_t i = 0; i < aiRS32(m, CAR_COUNT); i++) {
        if (m->faults != faults) return;                 /* port-only guard */
        uint32_t car = BLOCKS + (uint32_t)i * BLOCK_SZ;
        aiW8(m, car + 0x11d, 0);
        if (aiR8(m, car + 0x12c) != 0) { ai_8c09e800(m, car); continue; }

        {
            float own = aiRF(m, car + 0x10);
            uint32_t prev = aiR32(m, aiR32(m, car + 4) + 0x24);
            float lane = lane_8c09d9d4(m, prev, aiRS8(m, car + 0x121));
            float d = own - lane;
            float p = aiRF(m, car + 0x1c) * d;
            float q = 0.000244140625f * p;
            aiWF(m, car + 0x84, q + lane);
        }
        sp44 = 3.0f;
        if (aiR8(m, aiR32(m, car + 4) + 0x2a) == 1 || aiR8(m, car + 0x11c) != 0) {
            if (aiRF(m, car + 0x7c) > 0.3f && aiR8(m, car + 0x12e) == 0) aiW8(m, car + 0x12e, 1);
        }
        flag = 0;
        int human = aiR8(m, car + 0x120) == 0;           /* r9 */
        if (human) aiW32(m, car + 0xd8, aiR32(m, car + 0x3c));

        if (!human) {
            float v = aiRF(m, car + 0x7c);
            sp48 = v * v;
            float dist = 0.0f;
            uint32_t s = aiR32(m, car + 4);
            int32_t n = 0;
            while (100.0f > dist && n < (int32_t)(aiR32(m, SPL_COUNT) - 1u)) {
                s = nextSeg(m, s);
                if (aiRF(m, s + 0x10) == 0.0f) {
                    float a = aiRF(m, s + 0x0c);
                    dist = a - aiRF(m, aiR32(m, car + 4) + 0x0c);
                } else {
                    uint32_t c = aiR32(m, car + 4);
                    float dz = aiRF(m, c + 8) - aiRF(m, car + 0x28);
                    float dx = aiRF(m, c) - aiRF(m, car + 0x20);
                    float q = dz * dz, p = dx * dx;
                    dist = aiMsrSqrt(p + q);
                }
                n++;
                if (0.0f > dist) dist = dist + aiRF(m, LAP_LEN);
                if (m->faults != faults) return;
            }
            {
                float y = aiRF(m, s + 4);
                sp28 = aiRF(m, aiR32(m, car + 4) + 4) - y;
            }
            uint32_t mode = aiR32(m, HEIGHT_MODE);
            if (mode == 1) sp28 = 0.0f;
            else if (mode == 2) sp28 = -sp28;
            if (sp28 > 3.0f) {
                float t = aiRF(m, car + 0x10c) + 0.0f;
                sp24 = t + -0.002f;
            } else {
                sp24 = aiRF(m, car + 0x10c) + 0.0f;
            }
            sp40 = 200.0f;
            sp4 = 3.0f;
            sp20 = 0.0f;
        }

        uint32_t seg = aiR32(m, car + 4);                /* r13 */
        float ahead;                                     /* fr13 */
        {
            float c = aiRF(m, car + 0x38);
            ahead = aiRF(m, seg + 0x0c) - c;
        }
        if (0.0f > ahead) ahead = ahead + aiRF(m, LAP_LEN);
        float own = aiRF(m, car + 0x10);
        if (sp44 > own && !(own == 0.0f)) sp44 = own;
        if (sp4 > own && !(own == 0.0f) && !human && sp40 > ahead && aiR8(m, car + 0x132) != 1) {
            float d = ahead * sp24;
            d = d * 2.0f;
            if (sp48 - d > own * own) {
                sp4 = own;
                sp52 = (uint32_t)aiRS16(m, seg + 0x28);
                sp20 = ahead;
            }
        }
        sp32 = 0;
        sp36 = 0;

        float lim = 0.0f;                                /* fr14 */
        while (sp40 > ahead || !(ahead > 40.0f)) {
            if (sp36 >= (int32_t)(aiR32(m, SPL_COUNT) - 1u)) break;
            if (m->faults != faults) return;
            if (aiR8(m, seg + 0x2a) == 1 && 10.0f > ahead) aiW8(m, car + 0x12f, 1);
            seg = nextSeg(m, seg);
            sp36++;
            lim = lane_8c09d9d4(m, seg, aiRS8(m, car + 0x121));
            sp32++;
            if (sp32 >= aiRS32(m, SPL_COUNT)) break;
            if (aiRF(m, aiR32(m, car + 4) + 0x10) == 0.0f) {
                float c = aiRF(m, car + 0x38);
                ahead = aiRF(m, seg + 0x0c) - c;
            } else {
                ahead = ai_8c09efe4(m, car, seg);
            }
            if (0.0f > ahead) ahead = ahead + aiRF(m, LAP_LEN);

            if (!human) {
                int scale = 0, turnTest = 1;
                if ((laneWord(m, car, seg) & 3u) == 2u)
                    turnTest = (uint8_t)ai_8c09ea94(m, seg, 10.0f) != 0;
                if (turnTest) {
                    float side = (float)(int32_t)ai_8c09e97a(m, seg, 40.0f);
                    if (side > 0.0f && (aiRF(m, car + 0xd8) > 0.0f || aiR8(m, car + 0x133) != 0))
                        scale = 1;
                    else if (0.0f > side && (0.0f > aiRF(m, car + 0xd8) || aiR8(m, car + 0x133) != 0))
                        scale = 1;
                }
                if (scale) lim = lim * 0.7f;

                int32_t idx = aiRS8(m, car + 0x121);
                if (idx != 0 && (aiR32(m, GAME_MODE) == 1 ||
                                 (aiR32(m, GAME_MODE) == 6 && aiR32(m, GAME_SUB) == 9))) {
                    float cap = aiRF(m, LANE_CAP);
                    if (lim > cap) lim = cap;
                }
                if (sp44 > lim && !(lim == 0.0f) && (laneWord(m, car, seg) & 3u) == 0) sp44 = lim;
                if (sp4 > lim && !(lim == 0.0f) && (laneWord(m, car, seg) & 3u) != 1u) {
                    float x = aiRF(m, seg);
                    float dy = aiRF(m, seg + 4) - aiRF(m, car + 0x24);
                    float dx = x - aiRF(m, car + 0x20);
                    float dz = aiRF(m, seg + 8) - aiRF(m, car + 0x28);
                    float q = dz * dz;
                    float p = dx * dx; q = p + q;
                    p = dy * dy; q = p + q;
                    float sq = lim * lim;
                    q = aiMsrSqrt(q);
                    sp28 = dy / q;
                    float d = ahead * sp24;
                    d = d * 2.0f;
                    if (sp48 - d > sq) {
                        sp4 = lim;
                        sp52 = (uint32_t)aiRS16(m, seg + 0x28);
                        sp20 = ahead;
                    }
                }
            }

            if (ahead > 40.0f) {
                if (flag == 0) { ai_8c09e3d2(m, car, seg); flag = 1; }
                if (human) break;
                if (aiRF(m, car + 0x7c) > sp4) { aiWF(m, car + 0x8c, sp4); break; }
            }
        }

        if (aiR8(m, car + 0x120) == 0) continue;
        aiWF(m, car + 0x8c, sp4);
        if (3.0f > aiRF(m, car + 0x8c) && aiRF(m, car + 0x88) == 3.0f) {
            aiW32(m, car + 0x88, aiR32(m, car + 0x8c));
            aiW32(m, car + 0x118, sp52);
        } else if (!(aiRF(m, car + 0x88) == 3.0f)) {
            uint32_t c = aiR32(m, car + 4);
            int32_t k = aiRS16(m, c + 0x28);
            uint32_t at = aiR32(m, car + 0x118);
            int flat = aiRF(m, c + 0x10) == 0.0f;
            k = (int32_t)((uint32_t)k - at);
            if (flat) {
                int32_t a = k >= 0 ? k : (int32_t)(0u - (uint32_t)k);
                int32_t n = aiRS32(m, SPL_COUNT);
                n = (int32_t)((uint32_t)n + (0 > n ? 1u : 0u)) >> 1;
                if (a > n) k = (int32_t)(0u - (uint32_t)k);
            }
            if (k > 0) {
                float t = aiRF(m, car + 0x88);
                if (aiRF(m, car + 0x7c) - t > 0.1f) aiW8(m, car + 0x11c, 1);
                if (aiRF(m, car + 0x10c) > sp24 && !(sp28 > 5.0f)) aiW8(m, car + 0x11c, 1);
                aiWF(m, car + 0x88, 3.0f);
                aiW32(m, car + 0x118, (uint32_t)aiRS16(m, aiR32(m, car + 4) + 0x28));
            }
        }

        /* wall probe ahead along the car record's (-x, y, -z) row 2 */
        {
            float dir[3], origin[3], len;
            for (int j = 0; j < 3; j++) {
                uint32_t rec = CARS + (uint32_t)(aiRS8(m, car + 0x121) * (int32_t)CAR_SZ);
                float v = aiRF(m, rec + 0x20 + 4u * (uint32_t)j);
                dir[j] = j == 1 ? v : -v;
            }
            for (int j = 0; j < 3; j++) origin[j] = aiRF(m, car + 0x20 + 4u * (uint32_t)j);
            if (0.6f > aiRF(m, car + 0x7c)) len = 20.0f;
            else if (!(aiRF(m, car + 0x7c) > 1.5f)) {
                float t = aiRF(m, car + 0x7c) + -0.6f;
                t = t / 0.9f;
                t = 40.0f * t;
                len = t + 20.0f;
            } else len = 60.0f;
            if (aiR8(m, car + 0x133) != 0) len = 50.0f;
            uint8_t hit = (uint8_t)aiGeomRay(m, origin, dir, &sp8, len);
            lim = 0.0f;
            if (aiRF(m, car + 0x40) == 0.0f) {
                if (hit) aiWF(m, car + 0x40, sp8);
            } else if (hit && !(aiRF(m, car + 0x40) == 0.0f)) {
                float diff = aiRF(m, car + 0x40) - sp8;
                if (!(aiRF(m, car + 0xa8) == 0.0f)) {
                    float a = aiRF(m, car + 0xa8);
                    float mag = 0.0f > a ? -a : a;
                    lim = diff / mag;
                }
                aiWF(m, car + 0x40, sp8);
            }
            if (!hit) aiWF(m, car + 0x40, 0.0f);
        }
        /* 0x8c09f908..0x8c09f996 only compares; it has no effect. The flag byte is cleared. */
        flag = 0;

        if (!human && aiR32(m, STARTED) != 0) {
            if (aiR8(m, car + 0x11c) != 0) {
                aiWF(m, car + 0x9c, 1.0f);
                aiWF(m, car + 0x90, 0.0f);
                if (0.4f > aiRF(m, car + 0x7c)) aiW8(m, car + 0x11c, 0);
                else if (!(lim == 0.0f) && aiRF(m, WALL_MIN) > lim) aiW8(m, car + 0x11c, 0);
                continue;
            }
            int over = aiRF(m, car + 0x7c) > aiRF(m, car + 0x8c);
            if (!over && aiRF(m, car + 0x7c) > aiRF(m, car + 0x88)) {
                uint32_t s = aiR32(m, car + 0x118) * SEG_SZ + aiR32(m, SPL_BASE);
                float c = aiRF(m, car + 0x38);
                sp20 = aiRF(m, s + 0x0c) - c;
                if (0.0f > sp20) sp20 = sp20 + aiRF(m, LAP_LEN);
                over = 1;
            }
            if (over) { ai_8c09e4ba(m, car, sp20); continue; }
            if (aiR8(m, car + 0x132) == 1 || aiRF(m, car + 0x10) == 0.0f) {
                float t = aiRF(m, car + 0x10) + -0.015f;
                if (aiRF(m, car + 0x7c) > t) ai_8c09ef22(m, car, flag);
                else ai_8c09ecea(m, car, flag);
            } else if (aiRF(m, car + 0x8c) > aiRF(m, car + 0x7c)) {
                if (aiR8(m, car + 0x125) == 0) ai_8c09ecea(m, car, flag);
            }
            continue;
        }

        /* before the start: AI cars blip the throttle around a revs target */
        if (aiR32(m, STARTED) != 0) continue;
        if (aiR8(m, car + 0x120) == 0) continue;
        aiWF(m, car + 0x9c, 0.0f);
        {
            int32_t r = (int32_t)rand_8c02fc08(m) % 5;       /* 0x8c02fb40: signed remainder */
            uint32_t rec = CARS + (uint32_t)i * CAR_SZ;
            float k = 0.05f * (float)r;
            k = k + 0.7f;
            float target = aiRF(m, rec + 0x220) * k;
            if (aiR32(m, RB_SWITCH) != 0) {
                float k2 = 0.05f * (float)aiRS8(m, car + 0x129);
                k2 = k2 + 0.7f;
                target = aiRF(m, rec + 0x220) * k2;
            }
            float low = target * 0.5f;
            float rpm = aiRF(m, rec + 0x308);
            float step;
            if (aiR8(m, car + 0x130) == 0) {
                if (target > rpm) step = 0.1f;
                else { step = -0.1f; }
                float t = aiRF(m, car + 0x94);
                aiWF(m, car + 0x90, t + step);
                if (!(target > rpm)) aiW8(m, car + 0x130, 1);
            } else if (rpm > low) {
                float t = aiRF(m, car + 0x94);
                aiWF(m, car + 0x90, t + -0.1f);
            } else {
                float t = aiRF(m, car + 0x94);
                aiWF(m, car + 0x90, t + 0.1f);
                aiW8(m, car + 0x130, 0);
            }
            if (aiRF(m, car + 0x90) > 1.0f) aiWF(m, car + 0x90, 1.0f);
            else if (0.0f > aiRF(m, car + 0x90)) aiWF(m, car + 0x90, 0.0f);
        }
    }
}
