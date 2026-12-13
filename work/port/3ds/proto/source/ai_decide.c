/* AI decision tree (0x8c0a4be8, 0x8c0a47b4), from the SH-4 disassembly of MSR.BIN (load
 * 0x8c010000). Float operation order is the original's; FMAC is a rounded multiply then a
 * rounded add (as in the project oracle).
 * 0x8c0a4c28, 0x8c0a4ec4, 0x8c0a4ed6, 0x8c0a4ee0 are inside 0x8c0a4be8;
 * 0x8c0a4b9c and 0x8c0a4bd8 are inside 0x8c0a47b4. */
#include "ai_decide.h"
#include "ai_avoid.h"    /* ai_8c0a2384 */
#include "ai_geom.h"     /* ai_8c0a07e8, ai_8c0a0cda, aiGeomRay (0x8c09bdb4) */
#include "ai_line.h"     /* ai_8c0a18e8 */
#include "ai_rejoin.h"   /* ai_8c0a4596 */
#include "aidriver_math.h"

#define AI_BLOCKS   0x8c5481fcu  /* 0x144 bytes each */
#define CARS        0x8c51f79cu  /* 0x508 bytes each */
#define CAR_COUNT   0x8c1860f8u
#define K_A24       0x8c548a24u
#define K_A28       0x8c548a28u
#define K_A38       0x8c548a38u
#define MAIN_COUNT  0x8c5489ccu
#define MAIN_BASE   0x8c5489d0u
#define HEAD_BLEND  0x8c114930u  /* .data, 0 */
#define START_WORD  0x8c53b384u  /* read through 0x8c073ea0 */
#define MATH_ERRNO  0x8c545754u

static float K(uint32_t u){float f; memcpy(&f, &u, 4); return f;}
/* The oracle's arithmetic yields the quiet NaN 0x7fc00000 for any NaN result. */
static float nanQ(float v){return v != v ? K(0x7fc00000u) : v;}
static float absNeg(float v){return 0.0f > v ? -v : v;}
/* angle difference folded once into [-2048, 2048] */
static float wrap(float v){
    if (v > 2048.0f) v = nanQ(v - 4096.0f);
    else if (-2048.0f > v) v = nanQ(v + 4096.0f);
    return v;
}
/* The library maths wrappers store errno when the result is infinite or NaN. */
static void errnoEnd(AiMem *m){if (aiMsrErrno) aiW32(m, MATH_ERRNO, (uint32_t)aiMsrErrno);}
static float msrFmod(AiMem *m, float x, float y){aiMsrErrno = 0; float r = aiMsrFmod(x, y); errnoEnd(m); return r;}
static float msrAtan2(AiMem *m, float y, float x){aiMsrErrno = 0; float r = aiMsrAtan2(y, x); errnoEnd(m); return r;}

/* sqrt(a*a + b*b) as FMUL a, FMAC b, FSQRT */
static float hyp(float a, float b){
    float s = a * a, p = b * b;
    s = s + p;
    return nanQ(aiMsrSqrt(s));
}

/* Next segment, inlined twice in 0x8c0a47b4: a segment outside the main-line array that carries
 * a junction pointer continues at *junction; otherwise sequential with main-line wrap. */
static uint32_t nextSeg(AiMem *m, uint32_t s){
    uint32_t j = aiR32(m, s + 0x20), base = aiR32(m, MAIN_BASE);
    if (j != 0 && (s < base || s > base + (aiR32(m, MAIN_COUNT) - 1u) * 68u)) return aiR32(m, j);
    return s == base + (aiR32(m, MAIN_COUNT) - 1u) * 68u ? base : s + 68u;
}

/* 10 > distance(segment, block position) */
static int segNear(AiMem *m, uint32_t s, uint32_t A){
    float x = aiRF(m, A + 0x20), z = aiRF(m, A + 0x28);
    float dz = aiRF(m, s + 8) - z, dx = aiRF(m, s) - x;
    return 10.0f > hyp(dz, dx);
}

void ai_8c0a47b4(AiMem *m, uint32_t A){
    float x0 = aiRF(m, A + 0x20), dx = nanQ(aiRF(m, A + 0x2c) - x0);
    float z0 = aiRF(m, A + 0x28), dz = nanQ(aiRF(m, A + 0x34) - z0);
    float moved = hyp(dz, dx);
    const float slow = K(0x3c75c28fu); /* 0.015 */
    const float fr15 = 2.0f;           /* live in fr15 across every call below */
    uint32_t state = aiR8(m, A + 0x12c);

    if (state == 2) {
        int32_t index = aiRS8(m, A + 0x121);
        if (slow > aiRF(m, A + 0x7c) && !(aiRF(m, A + 0x98) == 0.0f)) {
            aiW8(m, A + 0x12c, 3);
            aiWF(m, A + 0xa4, 0.0f);
            return;
        }
        uint32_t car = CARS + (uint32_t)index * 0x508u;
        float dir[3], org[3], hit;
        dir[0] = aiRF(m, car + 0x20);
        dir[1] = aiRF(m, car + 0x24);
        dir[2] = aiRF(m, car + 0x28);
        org[0] = fr15 * dir[0]; org[0] = nanQ(aiRF(m, A + 0x20) + org[0]);
        org[1] = aiRF(m, A + 0x24);
        org[2] = fr15 * dir[2]; org[2] = nanQ(aiRF(m, A + 0x28) + org[2]);
        if (!(moved > 6.0f) && !aiGeomRay(m, org, dir, &hit, fr15)) return;
        org[0] = aiRF(m, A + 0x20);
        org[1] = aiRF(m, A + 0x24);
        org[2] = aiRF(m, A + 0x28);
        dir[0] = nanQ(dir[0] * -1.0f);
        dir[2] = nanQ(dir[2] * -1.0f);
        if (aiGeomRay(m, org, dir, &hit, 4.0f)) return;
        aiW8(m, A + 0x12c, 3);
        aiWF(m, A + 0xa4, 0.0f);
        return;
    }
    if (state == 3) {
        aiWF(m, A + 0xa4, 0.0f);
        if (!(slow > aiRF(m, A + 0x7c))) return;
        aiWF(m, A + 0xdc, aiRF(m, K_A38));
        aiWF(m, A + 0xd8, 0.0f);
        aiW8(m, A + 0x12c, 4);
        aiW8(m, A + 0x12d, 1);
        ai_8c0a07e8(m, A);
        ai_8c0a4596(m, A, fr15);
        return;
    }
    if (state == 4) {
        uint32_t s = aiR32(m, A + 4);
        int near_ = 0;
        if (aiR8(m, s + 0x2a) != 0) near_ = segNear(m, s, A);
        else if (aiR8(m, nextSeg(m, s) + 0x2a) != 0) near_ = segNear(m, nextSeg(m, aiR32(m, A + 4)), A);
        float want;
        if (near_) {
            uint32_t p = aiR32(m, A + 4);
            p = aiR32(m, p + 0x24); p = aiR32(m, p + 0x24); p = aiR32(m, p + 0x24);
            want = aiRF(m, p + 0x1c);
        } else {
            float lat = aiRF(m, A + 0x3c);
            if (lat > aiRF(m, A + 0x48) || aiRF(m, A + 0x4c) > lat) want = aiRF(m, A + 0xcc);
            else want = aiRF(m, A + 0xd0);
        }
        float diff = wrap(nanQ(aiRF(m, A + 0x78) - want));
        float adiff = absNeg(diff);
        float turn = absNeg(aiRF(m, A + 0xa8));
        turn = turn * 35.0f;
        if (!(turn > adiff)) return;
        aiWF(m, A + 0xdc, aiRF(m, K_A38));
        float w0 = aiRF(m, A + 0x48), w = aiRF(m, A + 0x4c);
        uint32_t seg = aiR32(m, A + 4);
        w = w + w0;
        float bias = aiRF(m, seg + 0x10);
        w = w / fr15;
        w = w + bias;
        aiWF(m, A + 0xd8, nanQ(w));
        aiW8(m, A + 0x12c, 0);
        aiW8(m, A + 0x12d, 1);
        ai_8c0a18e8(m, A, fr15);
        ai_8c0a0cda(m, A);
        return;
    }
    /* 0x8c0a4b9c */
    if (state == 11) {
        float h = aiRF(m, A + 0x78);
        float diff = wrap(nanQ(aiRF(m, A + 0xd0) - h));
        if (512.0f > absNeg(diff)) aiW8(m, A + 0x12c, 0);
    }
}

/* 0x8c0a4c28..0x8c0a4ecf: one block. */
static void block(AiMem *m, uint32_t i){
    uint32_t A = AI_BLOCKS + i * 0x144u, car = CARS + i * 0x508u;

    aiWF(m, A + 0x13c, nanQ(aiRF(m, A + 0x13c) + 1.0f));
    float limit = 10000.0f;
    if (aiRF(m, A + 0x13c) > limit) aiWF(m, A + 0x13c, limit);
    aiWF(m, A + 0xbc, nanQ(aiRF(m, A + 0xbc) + 1.0f));
    if (aiRF(m, A + 0xbc) > limit) aiWF(m, A + 0xbc, 100.0f);
    aiWF(m, A + 0x20, aiRF(m, car + 0x30));
    aiWF(m, A + 0x24, aiRF(m, car + 0x34));
    aiWF(m, A + 0x28, aiRF(m, car + 0x38));
    aiWF(m, A + 0x80, aiRF(m, A + 0x7c));
    {
        float vx = aiRF(m, car + 0x40), vy = aiRF(m, car + 0x44);
        float s = vy * vy;
        float vz = aiRF(m, car + 0x48), p = vx * vx;
        s = s + p;
        p = vz * vz;
        s = s + p;
        aiWF(m, A + 0x7c, nanQ(aiMsrSqrt(s)));
    }
    ai_8c0a2384(m);

    /* A+0xd4: velocity heading, 4096 units */
    {
        float x = aiRF(m, car + 0x48), y = -aiRF(m, car + 0x40);
        aiWF(m, A + 0xd4, msrAtan2(m, y, x));
        aiWF(m, A + 0xd4, nanQ(aiMsrRadTo4096(aiRF(m, A + 0xd4))));
        float t = -aiRF(m, A + 0xd4);
        aiWF(m, A + 0xd4, nanQ(t + 1024.0f));
        aiWF(m, A + 0xd4, nanQ(aiRF(m, A + 0xd4) + 4096.0f));
        aiWF(m, A + 0xd4, msrFmod(m, aiRF(m, A + 0xd4), 4096.0f));
    }
    if (aiRF(m, car + 0x40) == 0.0f && aiRF(m, car + 0x48) == 0.0f) aiWF(m, A + 0xd4, aiRF(m, A + 0x78));
    aiW32(m, A + 0x114, aiR32(m, 0x8c51fab0u + i * 0x508u)); /* car+0x314 */

    float oldHeading = aiRF(m, A + 0x78);
    uint32_t blend = aiR32(m, HEAD_BLEND);
    float fx = aiRF(m, car + 0x20), fz = aiRF(m, car + 0x28);
    if (blend != 0) {
        const float k = K(0x3c23d70au); /* 0.01 */
        float v = -aiRF(m, car + 0x40), p = k * aiRF(m, car + 0x20);
        fx = nanQ(v + p);
        v = -aiRF(m, car + 0x48); p = k * aiRF(m, car + 0x28);
        fz = nanQ(v + p);
    }
    float t = nanQ(aiMsrRadTo4096(msrAtan2(m, -fz, fx)));
    t = nanQ(t + 2048.0f);
    t = wrap(t);
    float u = 1024.0f - t;
    u = u + 4096.0f;
    float heading = msrFmod(m, nanQ(u), 4096.0f);
    float diff = wrap(nanQ(heading - aiRF(m, A + 0x78)));
    aiWF(m, A + 0xa8, diff);
    aiWF(m, A + 0x78, heading);
    if (aiR8(m, A + 0x120) == 0) return;

    aiWF(m, A + 0x94, aiRF(m, A + 0x90));
    aiWF(m, A + 0x90, 0.0f);
    aiWF(m, A + 0x98, aiRF(m, A + 0x9c));
    aiWF(m, A + 0x9c, 0.0f);
    float steer = aiRF(m, A + 0xa4);
    {   /* result unused; fmod may still write errno */
        float s = steer + oldHeading;
        s = s + 4096.0f;
        (void)aiMsr4096ToRad(msrFmod(m, nanQ(s), 4096.0f));
    }
    float ratio = nanQ(diff / steer);

    /* A+0xb4: gain nudged by (heading change / steer) while driving and the race runs */
    if (aiR8(m, A + 0x12c) == 0 && aiR32(m, START_WORD) != 0 &&
        !(steer == 0.0f) && aiR8(m, A + 0x12e) != 1) {
        float g = aiRF(m, A + 0xb4);
        float step = aiRF(m, K_A24);
        if (ratio > g && aiRF(m, K_A28) > g) {
            aiWF(m, A + 0xb4, nanQ(aiRF(m, A + 0xb4) + step));
        } else {
            g = aiRF(m, A + 0xb4);
            if (g > ratio && g > K(0x3d072b02u)) {
                float s = aiRF(m, A + 0xa4);
                if (512.0f > s && s > -512.0f) aiWF(m, A + 0xb4, nanQ(aiRF(m, A + 0xb4) - step));
            }
        }
    }
    /* 0x8c0a4eb8 reads A+0x12b into a flag that is overwritten before use. 0x8c0a4ec4: */
    if (aiR8(m, A + 0x12c) != 0) ai_8c0a47b4(m, A);
}

void ai_8c0a4be8(AiMem *m){
    /* 0x8c0a4ed6: the count is re-read on every pass */
    for (int32_t i = 0; i < aiRS32(m, CAR_COUNT); i++) {
        block(m, (uint32_t)i);
        if (m->faults) break;     /* port only: stop on an unmapped access */
    }
}
