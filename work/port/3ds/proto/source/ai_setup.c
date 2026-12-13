/* Composition layer, see ai_setup.h. The struct-style ports get views onto the AiMem buffers
 * (globals they keep as C members are copied in and written back). 0x8c0a3a2c / 0x8c0a3d30 are
 * the logic of proto aibrain_init.c restated on retail addresses, because that file maps every
 * segment pointer through one AiPath arena (junction words live in another range) and its hooks
 * cannot pass 0x8c0a18e8 the live fr15. Float order follows the SH-4 code; -ffp-contract=off. */
#include "ai_setup.h"
#include "ai_avoidTop.h"
#include "ai_decide.h"
#include "ai_geom.h"
#include "ai_line.h"
#include "ai_overtake1.h"
#include "ai_overtake2.h"
#include "ai_rejoin.h"
#include "ai_steer.h"
#include "aibrain.h"
#include "aidriver_math.h"
#include "aidriver_rank.h"
#include "aidriver_step.h"
#include "aidriver_track.h"
#include "airubber.h"
#include "route_guard.h"

#define BLOCKS   0x8c5481fcu
#define AISTRIDE 0x144u
#define CARS     0x8c51f79cu
#define CSTRIDE  0x508u
#define REC      0x8c1a2ae4u
#define RSTRIDE  0x28cu
#define G        0x8c186044u
#define NCARS    0x8c1860f8u
#define SEGCOUNT 0x8c5489ccu
#define SEGBASE  0x8c5489d0u
#define LAPLEN   0x8c548a2cu
#define GATE     0x8c548a44u
#define ERRNO    0x8c545754u
#define SPECS    0x8c191c48u

static void errnoEnd(AiMem *m){if (aiMsrErrno) aiW32(m, ERRNO, (uint32_t)aiMsrErrno);}
static int32_t carCount6(AiMem *m){int32_t n = aiRS32(m, NCARS); return n > 6 ? 6 : n;}

/* Host view of the segments: the region holding the main-line base. */
static int pathView(AiMem *m, AiPath *p){
    uint32_t base = aiR32(m, SEGBASE);
    memset(p, 0, sizeof *p);
    for (int i = 0; i < m->n; i++)
        if (base - m->r[i].addr < m->r[i].len) {
            p->arena = m->r[i].p; p->arenaAddr = m->r[i].addr; p->base = m->r[i].p + (base - m->r[i].addr);
            p->count = aiRS32(m, SEGCOUNT); p->lapLength = aiRF(m, LAPLEN);
            return 1;
        }
    (void)aiPtr(m, base, 68);
    return 0;
}

/* ---- struct aibrain.c leaves ------------------------------------------------------------- */
static void brainView(AiMem *m, AiBrainWorld *w){
    memset(w, 0, sizeof *w);
    w->blocks = aiPtr(m, BLOCKS, AIB_MAXC * AISTRIDE);
    w->blocksAddr = BLOCKS;
    w->rec = aiPtr(m, REC, AIB_MAXC * RSTRIDE);
    w->carCount = carCount6(m);
    memcpy(w->g, aiPtr(m, AIG_BASE, AIG_SIZE), AIG_SIZE);
}
static void brainStore(AiMem *m, const AiBrainWorld *w){memcpy(aiPtr(m, AIG_BASE, AIG_SIZE), w->g, AIG_SIZE);}

void ai_8c0a336e(AiMem *m){AiBrainWorld w; brainView(m, &w); aiBrainSortPositions(&w); brainStore(m, &w);}
void ai_8c0a4f00(AiMem *m){AiBrainWorld w; brainView(m, &w); aiBrainPedalFixups(&w);}
void ai_8c0a5010(AiMem *m){AiBrainWorld w; brainView(m, &w); aiBrainContactDebounce(&w); brainStore(m, &w);}

/* ---- race-start placement ---------------------------------------------------------------- */
static float cross(AiMem *m, uint32_t seg, uint32_t A){
    return aiPathCrossing(aiPtr(m, seg, 68), aiRF(m, A + 0x20), aiRF(m, A + 0x28));
}

void ai_8c0a3a2c(AiMem *m, uint32_t A){
    int32_t idx = aiRS8(m, A + 0x121);
    aiW32(m, 0x8c548a4cu + 4u * (uint32_t)idx, 0);
    aiW32(m, 0x8c548a64u + 4u * (uint32_t)idx, 0);
    uint32_t k = (A - BLOCKS) / AISTRIDE;
    int32_t laneSel = aiRS32(m, CARS + k * CSTRIDE + 0x41c);
    uint32_t base = aiR32(m, SEGBASE);
    aiW32(m, A + 4, base);
    float x = aiRF(m, A + 0x20), z = aiRF(m, A + 0x28);
    float dz = aiRF(m, base + 8) - z, dx = aiRF(m, base) - x;
    float p = dz * dz, q = dx * dx;
    float best = p + q;
    for (int32_t i = 0; !(i > aiRS32(m, SEGCOUNT) - 1) && !m->faults; i++) {
        uint32_t s = aiR32(m, SEGBASE) + (uint32_t)i * 68u;
        float ex = aiRF(m, s) - aiRF(m, A + 0x20), ez = aiRF(m, s + 8) - aiRF(m, A + 0x28);
        float a = ez * ez, b = ex * ex, d2 = a + b;
        float dh = aiRF(m, s + 0x1c) - aiRF(m, A + 0x78);
        if (dh > 2048.0f) dh = dh - 4096.0f;
        else if (-2048.0f > dh) dh = dh + 4096.0f;
        float adh = (0.0f > dh) ? -dh : dh;
        if (best > d2 && 1024.0f > adh) { best = d2; aiW32(m, A + 4, s); }
    }
    float cur = cross(m, aiR32(m, A + 4), A);
    base = aiR32(m, SEGBASE);
    if (cur > 0.0f) {
        uint32_t s = aiR32(m, A + 4);
        uint32_t last = base + (uint32_t)(aiRS32(m, SEGCOUNT) - 1) * 68u, nx;
        if (aiR32(m, s + 0x20) != 0 && !(s >= base && !(s > last))) nx = aiR32(m, aiR32(m, s + 0x20));
        else nx = (s == last) ? base : s + 68u;
        aiW32(m, A + 4, nx);
        cur = cross(m, nx, A);
    }
    uint32_t prev;
    if (aiR32(m, A + 4) == aiR32(m, SEGBASE)) prev = aiR32(m, SEGBASE) + (uint32_t)(aiRS32(m, SEGCOUNT) - 1) * 68u;
    else prev = aiR32(m, A + 4) - 68u;
    aiW32(m, A + 0x108, aiR32(m, A + 4) + 44u + 4u * (uint32_t)aiRS8(m, A + 0x121));
    aiW32(m, A + 0x108, aiR32(m, A + 0x108) + 4u * (uint32_t)laneSel);
    float pc = cross(m, prev, A);
    aiW32(m, A + 8, prev);
    ai_8c0a18e8(m, A, cur);            /* fr15 holds the current-segment crossing here */
    ai_8c0a358c(m, A, 0, pc, cur);
    {   /* 0x8c0a34bc(A, 0.0) */
        AiBrainWorld w; memset(&w, 0, sizeof w);
        w.blocks = aiPtr(m, A, AISTRIDE);
        w.startWord = aiRS32(m, 0x8c53b384u);
        w.word53b388 = aiRS32(m, 0x8c53b388u);
        memcpy(aiBrainG(&w, AIG_LAPLEN), aiPtr(m, LAPLEN, 4), 4);
        aiBrainLapCount(&w, 0, 0.0f);
    }
    ai_8c09fc36(m, A);
    aiW32(m, A + 0xd8, aiR32(m, A + 0x3c));
    aiW32(m, A + 0xdc, aiR32(m, 0x8c548a38u));
}

void ai_8c0a3d30(AiMem *m, uint32_t i){
    if (aiR16(m, GATE) == 0) return;
    uint32_t A = BLOCKS + i * AISTRIDE, car = CARS + i * CSTRIDE;
    uint32_t keep = aiR32(m, A + 4);
    memset(aiPtr(m, A, AISTRIDE), 0, AISTRIDE);
    aiW32(m, A + 4, keep); aiW32(m, A + 8, keep);
    aiW8(m, A + 0x121, i);
    aiW32(m, A + 0x140, 0);
    aiW8(m, A + 0x120, aiR32(m, car + 0x418) == 0 ? 1 : 0);
    aiW32(m, A + 0x10c, aiR32(m, car + 0x2bc));
    aiMsrErrno = 0;
    float h = aiMsrRadTo4096(aiMsrAtan2(-aiRF(m, car + 0x28), aiRF(m, car + 0x20)));
    h = h + 2048.0f;
    if (h > 2048.0f) h = h - 4096.0f;
    else if (-2048.0f > h) h = h + 4096.0f;
    float t = 5120.0f - h;
    aiWF(m, A + 0x78, t);
    aiWF(m, A + 0x78, aiMsrFmod(t, 4096.0f));
    errnoEnd(m);
    aiWF(m, A + 0xac, 0.0f);
    aiW32(m, 0x8c548a28u, 0x3dcccccdu);               /* 0.1 */
    aiW32(m, 0x8c548a24u, 0x3c23d70au);               /* 0.01 */
    aiW32(m, A + 0xb4, aiR32(m, 0x8c548a28u));
    aiW8(m, A + 0x12d, 1);
    aiW32(m, A + 0xf0, 0x40a00000u);                  /* 5 */
    aiW32(m, A + 0xf8, 0x41a00000u);                  /* 20 */
    aiW32(m, A + 0xfc, 0x41000000u);                  /* 8 */
    aiWF(m, A + 0x100, 1.0f);
    for (uint32_t o = 0; o < 12; o += 4) aiW32(m, A + 0x20 + o, aiR32(m, car + 0x30 + o));
    ai_8c0a3a2c(m, A);
    aiW32(m, A + 0x48, aiR32(m, aiR32(m, A + 4) + 0x14));
    aiW32(m, A + 0x4c, aiR32(m, aiR32(m, A + 4) + 0x18));
    aiWF(m, A + 0x104, 1.0f);
    aiW32(m, A + 0xdc, 0x40a00000u);
    aiWF(m, A + 0x18, 1.0f);
    aiW32(m, A + 0x7c, aiR32(m, A + 0x10));
    aiW32(m, A + 0x84, aiR32(m, A + 0x10));
    aiW32(m, A + 0x88, 0x40400000u);                  /* 3 */
    aiW32(m, A + 0x118, (uint32_t)aiRS16(m, aiR32(m, A + 4) + 0x28));
    aiW32(m, A + 0xf4, 0x40800000u);                  /* 4 */
    aiW32(m, A + 0x138, 0x420c0000u);                 /* 35 */
    aiW32(m, A + 0x13c, 0x461c4000u);                 /* 10000 */
    aiW32(m, AIG_LIST_PROG + 4u + 4u * i, A);
    aiW32(m, AIG_LIST_RANK + 4u + 4u * i, A);
}

/* ---- tick -------------------------------------------------------------------------------- */
void ai_8c0a4f6c(AiMem *m, float fr15){
    if (aiR16(m, GATE) != 0) {
        ai_8c0a4be8(m);
        ai_8c0a4346(m);
        ai_8c0a336e(m);
        /* retail passes whatever fr11 the earlier callees left; it matters only on an exact tie
         * inside 0x8c0a1d4c (see ai_avoid.h) */
        ai_8c09ffca(m, 0.0f);
        ai_8c0a3154(m, 0.0f);
        ai_8c09f0ee(m);
        ai_8c0a3f38(m, fr15);
        ai_8c0a4f00(m);
    }
    ai_8c0a5010(m);
    /* 0x8c0aeae4: debug overlay, returns at once while the .data word 0x8c114b08 is -1 */
}

/* ---- control output ---------------------------------------------------------------------- */
void ai_8c0a5538(AiMem *m, uint32_t car, uint32_t i){
    AiDriverWorld w; AiPath path;
    memset(&w, 0, sizeof w);
    if (i >= AI_MAX_CARS || !pathView(m, &path)) return;
    for (uint32_t k = 0; k < AI_MAX_CARS; k++) w.cars[k] = aiPtr(m, CARS + k * CSTRIDE, CSTRIDE);
    w.cars[i] = aiPtr(m, car, CSTRIDE);
    w.blocks = aiPtr(m, BLOCKS, AI_MAX_CARS * AISTRIDE);
    w.carCount = carCount6(m);
    w.path = &path;
    uint8_t *pad = aiPtr(m, 0x8c114934u, 20);
    memcpy(w.pad, pad, 20);
    w.rng = aiR32(m, 0x8c11491cu);
    w.raceTimeMs = aiRS32(m, 0x8c53bb00u);
    for (uint32_t k = 0; k < AI_MAX_CARS; k++) {
        w.hornTimer[k] = aiRS32(m, 0x8c548aa4u + 4u * k);
        w.nearHuman[k] = aiRS32(m, 0x8c54d4a4u + 4u * k);
    }
    w.hornFlag = aiRS32(m, 0x8c548ae4u);
    w.debugOverlay = aiRS32(m, 0x8c114b08u);
    {
        float *f[8] = {&w.p.deadBand, &w.p.counterGain, &w.p.gainScale, &w.p.minSpeed, &w.p.minAlong,
                       &w.p.lateralLimit, &w.p.edgeMargin, &w.p.pedalMin};
        for (uint32_t k = 0; k < 8; k++) *f[k] = aiRF(m, 0x8c114948u + 4u * k);
        w.p.flags = aiRS32(m, 0x8c114968u);
        w.p.steerSlew = aiRF(m, 0x8c0f7340u);
        w.p.edgeSteerOff = aiRS32(m, 0x8c0f736cu);
    }
    aiMsrErrno = 0;
    aiDriverOutput(&w, (int32_t)i);
    errnoEnd(m);
    memcpy(pad, w.pad, 20);
    aiW32(m, 0x8c11491cu, w.rng);
    for (uint32_t k = 0; k < AI_MAX_CARS; k++) {
        aiW32(m, 0x8c548aa4u + 4u * k, (uint32_t)w.hornTimer[k]);
        aiW32(m, 0x8c54d4a4u + 4u * k, (uint32_t)w.nearHuman[k]);
    }
    aiW32(m, 0x8c548ae4u, (uint32_t)w.hornFlag);
}

/* ---- race order -------------------------------------------------------------------------- */
void ai_8c07e900(AiMem *m){
    AiRankWorld w;
    w.blocks = aiPtr(m, BLOCKS, 6 * AISTRIDE);
    w.drivers = aiPtr(m, REC, 6 * RSTRIDE);
    w.carCount = carCount6(m);
    if (w.carCount < 1) return;
    for (uint32_t k = 0; k < 6; k++) w.order[k] = aiRS32(m, 0x8c1a3a2cu + 4u * k);
    w.spread = aiRF(m, 0x8c1a3a44u);
    w.lapLength = aiRF(m, LAPLEN);
    w.clock = aiRF(m, 0x8c545718u);
    aiRaceOrderUpdate(&w);
    for (uint32_t k = 0; k < 6; k++) aiW32(m, 0x8c1a3a2cu + 4u * k, (uint32_t)w.order[k]);
    aiWF(m, 0x8c1a3a44u, w.spread);
}

/* ---- rubber band ------------------------------------------------------------------------- */
void ai_8c07ebec(AiMem *m){
    AiRubberWorld w; memset(&w, 0, sizeof w);
    w.rec = aiPtr(m, REC, 6 * RSTRIDE);
    w.spec = aiPtr(m, SPECS, 4);
    w.blocks = aiPtr(m, BLOCKS, 6 * AISTRIDE);
    w.blocksAddr = BLOCKS;
    w.carCount = aiRS32(m, NCARS);
    if (w.carCount < 1 || w.carCount > 6) return;
    for (int32_t k = 0; k < w.carCount; k++)       /* every rating read must be mapped */
        (void)aiPtr(m, SPECS + aiR32(m, REC + (uint32_t)k * RSTRIDE) * 0x1bcu + 0x20u, 4);
    if (m->faults) return;
    for (uint32_t k = 0; k < 7; k++) w.rankList[k] = aiR32(m, AIG_LIST_RANK + 4u * k);
    for (uint32_t k = 0; k < 6; k++) w.order[k] = aiRS32(m, 0x8c1a3a2cu + 4u * k);
    w.gameMode = aiRS32(m, G + 0xb8u);
    w.raceType = aiRS32(m, G + 0xd8u);
    w.flag2ee0 = aiRS32(m, G + 0x2ee0u);
    w.flag1defc = aiRS32(m, G + 0x1defcu);
    w.word186124 = aiRS32(m, 0x8c186124u);
    w.focusCar = aiRS32(m, aiR32(m, 0x8c5215ccu) + 0x414u);
    w.raceTimeMs = aiRS32(m, 0x8c53bb00u);
    for (uint32_t k = 0; k < 15; k++) w.P[k] = aiRF(m, 0x8c53bb04u + 4u * k);
    for (uint32_t k = 0; k < 4; k++) w.boost[k] = aiRF(m, 0x8c114b0cu + 4u * k);
    w.trackLength = aiRF(m, LAPLEN);
    w.cap = aiRF(m, 0x8c114680u);
    w.debugFlag = aiRS32(m, 0x8c0f7694u);
    aiMsrErrno = 0;
    aiRubberUpdate(&w);
    errnoEnd(m);
    aiWF(m, 0x8c114b0cu, w.boost[0]);
}

/* ---- handover ---------------------------------------------------------------------------- */
typedef struct { AiMem *m; uint32_t A; } Hand;
static void handTracker(void *c, uint8_t *A){Hand *h = c; (void)A; ai_8c0a07e8(h->m, h->A);}

void ai_8c0a5752(AiMem *m, uint32_t i){
    Hand h = {m, BLOCKS + i * AISTRIDE};
    AiPath path;
    if (!pathView(m, &path)) return;
    RgStuckHooks hooks; memset(&hooks, 0, sizeof hooks);
    hooks.ctx = &h; hooks.tracker = handTracker;
    rgHandToAi(&path, aiPtr(m, CARS + i * CSTRIDE, CSTRIDE), aiPtr(m, h.A, AISTRIDE), &hooks);
}
