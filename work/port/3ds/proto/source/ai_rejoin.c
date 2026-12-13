/* Rejoin and recovery, from the SH-4 disassembly of MSR.BIN. Float operation order is the
 * original's; FMAC is a rounded multiply then a rounded add (as in the project oracle). */
#include "ai_rejoin.h"
#include "ai_geom.h"
#include "ai_line.h"
#include "aidriver_math.h"
#include "route_guard.h"

#define AI_BLOCKS    0x8c5481fcu  /* 0x144 bytes each */
#define CARS         0x8c51f79cu  /* 0x508 bytes each */
#define RECORDS      0x8c1a2ae4u  /* 0x28c bytes each */
#define ORDER        0x8c548994u  /* u32[1..n]: AI block addresses */
#define CAR_COUNT    0x8c1860f8u
#define K_A28        0x8c548a28u
#define K_A38        0x8c548a38u
#define MAIN_COUNT   0x8c5489ccu
#define MAIN_BASE    0x8c5489d0u
#define STUCK_COUNT  0x8c548a4cu  /* s32[6] */
#define STUCK_GATE   0x8c114914u  /* .data, 60 */
#define STUCK_SPEED  0x8c0f7344u  /* .data, 0.05 */
#define MATH_ERRNO   0x8c545754u

/* The oracle's arithmetic yields the quiet NaN 0x7fc00000 for any NaN result. */
static float nanQ(float v){if (v != v) {uint32_t u = 0x7fc00000u; memcpy(&v, &u, 4);} return v;}
static float absNeg(float v){return 0.0f > v ? -v : v;}
/* angle difference folded once into [-2048, 2048] */
static float wrap(float v){
    if (v > 2048.0f) v = v - 4096.0f;
    else if (-2048.0f > v) v = v + 4096.0f;
    return v;
}

void ai_8c0a3f38(AiMem *m, float fr15){
    for (int32_t i = 1; !(i > aiRS32(m, CAR_COUNT)); i++) {
        uint32_t A = aiR32(m, ORDER + 4u * (uint32_t)i);
        float off = aiRF(m, A + 0x3c) - aiRF(m, A + 0xd8);
        float aoff = absNeg(off);
        float turn = aiRF(m, A + 0xd0) - aiRF(m, A + 0x78);
        turn = wrap(turn);
        float aturn = absNeg(turn);
        if (0.5f > aoff && 256.0f > aturn) aiW8(m, A + 0x123, 0);
        uint32_t rec = RECORDS + (uint32_t)(aiRS8(m, A + 0x121) * 0x28c);
        if (!aiR32(m, rec + 0x220) || aiRF(m, A + 0xdc) > 10.0f) {
            if (!(aiRF(m, A + 0xd8) == 0.0f)) {
                if (!aiR8(m, A + 0x123)) {
                    if (aiRF(m, A + 0xb8) > 23.0f && !(aiRF(m, K_A38) + 0.3f > aiRF(m, A + 0xdc)))
                        aiWF(m, A + 0xdc, nanQ(aiRF(m, A + 0xdc) - 0.3f));
                    else if (27.0f > aiRF(m, A + 0xb8) && 10.0f > aiRF(m, A + 0xdc))
                        aiWF(m, A + 0xdc, nanQ(aiRF(m, A + 0xdc) + 0.3f));
                }
            } else if (!aiR8(m, A + 0x123)) {
                if (!(aiRF(m, K_A38) + 0.2f > aiRF(m, A + 0xdc)))
                    aiWF(m, A + 0xdc, nanQ(aiRF(m, A + 0xdc) - 0.2f));
            }
        }
        /* 0x8c0a40e2 */
        ai_8c0a18e8(m, A, fr15);
        ai_8c0a0cda(m, A);
        if (aiR8(m, A + 0x12c) == 3) aiWF(m, A + 0x8c, 0.1f);
        if (m->faults) break;     /* port only: stop on an unmapped access */
    }
}

/* The segment after `seg`: a junction link is followed only from outside the main array. */
static uint32_t nextSegment(AiMem *m, uint32_t seg){
    uint32_t base = aiR32(m, MAIN_BASE), link = aiR32(m, seg + 0x20);
    if (link && (seg < base || seg > base + (aiR32(m, MAIN_COUNT) - 1u) * 68u)) return aiR32(m, link);
    return seg == base + (aiR32(m, MAIN_COUNT) - 1u) * 68u ? base : seg + 68u;
}

/* horizontal distance from the AI block position A+0x20/+0x28 to a segment point */
static float distanceTo(AiMem *m, uint32_t seg, uint32_t A){
    float dz = aiRF(m, seg + 8) - aiRF(m, A + 0x28);
    float dx = aiRF(m, seg) - aiRF(m, A + 0x20);
    float s = dz * dz, t = dx * dx;
    s = s + t;
    return aiMsrSqrt(s);
}

void ai_8c0a4596(AiMem *m, uint32_t A, float fr15){
    int corner = 0;
    uint32_t seg = aiR32(m, A + 4);
    if (aiR8(m, seg + 0x2a)) {
        corner = 10.0f > distanceTo(m, seg, A);
    } else {
        uint32_t next = nextSegment(m, aiR32(m, A + 4));
        if (aiR8(m, next + 0x2a)) {
            next = nextSegment(m, aiR32(m, A + 4));
            corner = 10.0f > distanceTo(m, next, A);
        }
    }
    float heading;
    if (corner) {
        uint32_t s = aiR32(m, A + 4);
        s = aiR32(m, s + 0x24); s = aiR32(m, s + 0x24); s = aiR32(m, s + 0x24);
        heading = aiRF(m, s + 0x1c);
    } else {
        float s = aiRF(m, A + 0x3c);
        int inside = aiRF(m, A + 0x48) > s && s > aiRF(m, A + 0x4c);
        heading = aiRF(m, A + (inside ? 0xd0u : 0xccu));
    }
    float d = wrap(heading - aiRF(m, A + 0x78));
    if (256.0f > absNeg(d)) {
        aiWF(m, A + 0xdc, aiRF(m, K_A38));
        float hi = aiRF(m, A + 0x48), v = aiRF(m, A + 0x4c);
        v = v + hi;
        float w10 = aiRF(m, aiR32(m, A + 4) + 0x10);
        v = v / 2.0f;
        v = v + w10;
        aiWF(m, A + 0xd8, nanQ(v));
        aiW8(m, A + 0x12c, 0);
        aiW8(m, A + 0x12d, 1);
        ai_8c0a18e8(m, A, fr15);
        ai_8c0a0cda(m, A);
    } else {
        aiWF(m, A + 0xa4, 0.0f > d ? -512.0f : 512.0f);
    }
}

/* ---- 0x8c0a50d0 ---- */
typedef struct { AiMem *m; uint32_t A; } Ctx;

/* The retail maths wrappers write errno as they fail. rgStuckStep reports it through
 * aiMsrErrno and the callees reset that global, so store it before each callee. */
static void errnoFlush(AiMem *m){
    if (aiMsrErrno) aiW32(m, MATH_ERRNO, (uint32_t)aiMsrErrno);
    aiMsrErrno = 0;
}
static void hookTracker(void *p, uint8_t *a){Ctx *c = p; (void)a; errnoFlush(c->m); ai_8c0a07e8(c->m, c->A); aiMsrErrno = 0;}
static void hookResume(void *p, uint8_t *a){Ctx *c = p; (void)a; errnoFlush(c->m); ai_8c0a4596(c->m, c->A, 0.0f); aiMsrErrno = 0;}
static void hookResetA(void *p, uint8_t *a){Ctx *c = p; (void)a; errnoFlush(c->m); ai_8c0a18e8(c->m, c->A, 0.0f); aiMsrErrno = 0;}
static void hookResetB(void *p, uint8_t *a){Ctx *c = p; (void)a; errnoFlush(c->m); ai_8c0a0cda(c->m, c->A); aiMsrErrno = 0;}
static int hookRay(void *p, const float origin[3], const float dir[3], float *out, float len){
    Ctx *c = p;
    errnoFlush(c->m);
    int hit = aiGeomRay(c->m, origin, dir, out, len);
    aiMsrErrno = 0;
    return hit;
}

void ai_8c0a50d0(AiMem *m, uint32_t i){
    Ctx c = { m, AI_BLOCKS + i * 0x144u };
    uint32_t cnt = STUCK_COUNT + 4u * i, faults = m->faults;
    uint8_t *a = aiPtr(m, c.A, RG_AI_SIZE);
    const uint8_t *car = aiPtr(m, CARS + i * 0x508u, RG_CAR_SIZE);
    if (m->faults != faults) return;   /* port only: the dummy buffer is too small for a record */
    int32_t count = aiRS32(m, cnt);
    RgStuckParams p;
    p.frameGate = aiRS32(m, STUCK_GATE);
    p.minSpeed = aiRF(m, STUCK_SPEED);
    p.stateParam = aiRF(m, K_A28);
    p.resetParam = aiRF(m, K_A38);
    RgStuckHooks h = { &c, hookTracker, hookRay, hookResume, hookResetA, hookResetB };
    aiMsrErrno = 0;
    rgStuckStep(a, car, &count, &p, &h);
    errnoFlush(m);
    aiW32(m, cnt, (uint32_t)count);
}
