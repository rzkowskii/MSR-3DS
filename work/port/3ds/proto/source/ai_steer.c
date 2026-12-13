/* Port of 0x8c09fc36, 0x8c0a358c, 0x8c0a3f08, 0x8c0a417a and the
 * composition of 0x8c0a4346, from the SH-4 disassembly of MSR.BIN (load 0x8c010000). */
#include "ai_steer.h"
#include "ai_avoid.h"   /* ai_8c0a30c8 */
#include "ai_geom.h"    /* ai_8c0a412e */
#include "aidriver_math.h"
#include "aidriver_track.h"
#include "route_guard.h"
#include "aibrain.h"

#define G_SEGCOUNT 0x8c5489ccu
#define G_SEGBASE  0x8c5489d0u
#define G_LAPLEN   0x8c548a2cu
#define G_K_A28    0x8c548a28u
#define G_ERRNO    0x8c545754u
#define G_CARS     0x8c1860f8u
#define G_ORDER    0x8c548994u
#define G_REC      0x8c1a2ae4u   /* racer records, stride 0x28c */
#define G_START    0x8c53b384u
#define G_NOLAP    0x8c53b388u

static float K(uint32_t u){float f; memcpy(&f, &u, 4); return f;}

/* The library maths wrappers store 0x44c/0x44d to 0x8c545754 on an inf/NaN result. */
static void errnoBegin(void){aiMsrErrno = 0;}
static void errnoEnd(AiMem *m){if (aiMsrErrno) aiW32(m, G_ERRNO, (uint32_t)aiMsrErrno);}

/* last main-line segment address: base + (count-1)*68 */
static uint32_t lastSeg(AiMem *m, uint32_t base){return base + (aiR32(m, G_SEGCOUNT) - 1u) * 68u;}

/* Next segment as inlined in 0x8c0a358c: a segment outside the main-line array that carries a
 * junction pointer continues at *junction; everything else is sequential with main-line wrap. */
static uint32_t nextSeg(AiMem *m, uint32_t s){
    uint32_t base = aiR32(m, G_SEGBASE), j = aiR32(m, s + 0x20);
    if (j != 0 && (s < base || s > lastSeg(m, base))) return aiR32(m, j);
    return s == lastSeg(m, base) ? base : s + 68u;
}

#ifndef AI_STEER_EXTERN_3F08 /* ai_branch.c carries an identical definition, which wins when both are linked */
__attribute__((weak))
uint32_t ai_8c0a3f08(AiMem *m, float x0, float z0, float x1, float z1, float px, float pz){
    (void)m;
    float t = z0 - z1, dz = z1 - z0, a = x1 - x0, b = x0 - x1, p;
    t = t * px;
    p = pz * a; t = t + p;
    p = z0 * b; t = t + p;
    p = x0 * dz; t = t + p;
    return (int16_t)aiMsrFtrc(t) > 0;
}
#endif

/* one wrap of an angle difference into [-2048, 2048] */
static float wrap(float d){
    if (d > 2048.0f) d = d - 4096.0f;
    else if (-2048.0f > d) d = d + 4096.0f;
    return d;
}
static float absf(float v){return 0.0f > v ? -v : v;} /* -0.0 stays -0.0, as retail */

/* 0x8c0a358c..0x8c0a3600 through proto rgTrackProgress, on a two-segment private view. */
static void progress(AiMem *m, uint32_t A, float prev, float cur){
    uint8_t segs[2 * 68], blk[0x40];
    uint32_t s = aiR32(m, A + 4), ps = aiR32(m, s + 0x24), fake = 0x1000u, fakePrev = 0x1044u;
    memcpy(segs, aiPtr(m, s, 68), 68);
    memcpy(segs + 68, aiPtr(m, ps, 68), 68);
    memcpy(segs + 0x24, &fakePrev, 4);
    memset(blk, 0, sizeof blk);
    memcpy(blk + 4, &fake, 4);
    memcpy(blk + 0x1c, aiPtr(m, A + 0x1c, 4), 4);
    memcpy(blk + 0x38, aiPtr(m, A + 0x38, 4), 4);
    AiPath path; memset(&path, 0, sizeof path);
    path.arena = segs; path.arenaAddr = fake; path.base = segs; path.count = 2;
    path.lapLength = aiRF(m, G_LAPLEN);
    rgTrackProgress(&path, blk, prev, cur);
    memcpy(aiPtr(m, A + 0x1c, 4), blk + 0x1c, 4);
    memcpy(aiPtr(m, A + 0x38, 4), blk + 0x38, 4);
}

void ai_8c0a358c(AiMem *m, uint32_t A, uint32_t mode, float prev, float cur){
    (void)mode;
    const float k = 4096.0f, q = K(0x39800000u); /* 1/4096 */
    errnoBegin();
    uint32_t ps = aiR32(m, aiR32(m, A + 4) + 0x24);
    progress(m, A, prev, cur);

    if (aiR8(m, A + 0x12e) == 1) {
        /* skip the corner-flagged run starting at A+4 (to the first segment with +0x2a == 0),
         * then four segments further */
        uint32_t s = aiR32(m, A + 4);
        uint32_t guard = 0;
        while (aiR8(m, s + 0x2a) != 0) {
            s = nextSeg(m, s);
            if (m->faults) break;
            if (++guard > 0x10000u) { (void)aiPtr(m, 0, 4); break; } /* retail loops for ever: report a fault */
        }
        for (int i = 0; i < 4; i++) s = nextSeg(m, s);
        float h = aiRF(m, A + 0x78);
        float d = wrap(aiRF(m, s + 0x1c) - h);
        float ad = absf(d);
        float w = absf(aiRF(m, A + 0xa8));
        float lim = aiRF(m, A + 0x138) * w;
        if (K(0x3dcccccdu) > aiRF(m, A + 0x7c) || lim > ad) {
            aiW8(m, A + 0x12e, 2);
            aiW8(m, A + 0x12f, 0);
            aiW32(m, A + 0xb4, aiR32(m, G_K_A28));
        }
    }

    {   /* heading blend A+0xd0 */
        uint32_t s = aiR32(m, A + 4);
        float d = wrap(aiRF(m, s + 0x1c) - aiRF(m, ps + 0x1c));
        float v = d * aiRF(m, A + 0x1c);
        float h = aiRF(m, ps + 0x1c);
        v = v / k; v = v + h;
        aiWF(m, A + 0xd0, v);
        aiWF(m, A + 0xd0, aiRF(m, A + 0xd0) + k);
        aiWF(m, A + 0xd0, aiMsrFmod(aiRF(m, A + 0xd0), k));
    }
    /* target point A+0x54/0x58/0x5c on the segment, in the retail order x, z, y */
    {
        static const uint8_t src[3] = {0, 8, 4}, dst[3] = {0x54, 0x58, 0x5c};
        for (int i = 0; i < 3; i++) {
            uint32_t s = aiR32(m, A + 4);
            float p = aiRF(m, ps + src[i]), c = aiRF(m, s + src[i]);
            float t = aiRF(m, A + 0x1c);
            float d = c - p;
            d = d * t;
            d = q * d;
            aiWF(m, A + dst[i], p + d);
        }
    }
    {
        float dx = aiRF(m, A + 0x54) - aiRF(m, A + 0x20);
        float dz = aiRF(m, A + 0x58) - aiRF(m, A + 0x28);
        aiWF(m, A + 0xcc, aiMsrAtan2(-dz, dx));
        aiWF(m, A + 0xcc, aiMsrRadTo4096(aiRF(m, A + 0xcc)));
        aiWF(m, A + 0xcc, -aiRF(m, A + 0xcc) + 1024.0f);
        aiWF(m, A + 0xcc, aiRF(m, A + 0xcc) + k);
        aiWF(m, A + 0xcc, aiMsrFmod(aiRF(m, A + 0xcc), k));
    }
    aiW32(m, A + 0x44, aiR32(m, A + 0x3c));
    {
        float dx = aiRF(m, A + 0x54) - aiRF(m, A + 0x20);
        float dz = aiRF(m, A + 0x28) - aiRF(m, A + 0x58);
        float s2 = dz * dz, p = dx * dx;
        s2 = s2 + p;
        aiWF(m, A + 0x3c, aiMsrSqrt(s2));
    }
    {
        float pz = aiRF(m, A + 0x28), px = aiRF(m, A + 0x20);
        uint32_t s = aiR32(m, A + 4);
        if (ai_8c0a3f08(m, aiRF(m, ps), aiRF(m, ps + 8), aiRF(m, s), aiRF(m, s + 8), px, pz))
            aiWF(m, A + 0x3c, aiRF(m, A + 0x3c) * -1.0f);
    }
    {
        uint32_t s = aiR32(m, A + 4);
        if (!(aiRF(m, s + 0x10) == 0.0f))
            aiWF(m, A + 0x3c, aiRF(m, A + 0x3c) + aiRF(m, s + 0x10));
    }
    /* 0x8c0a3958..0x8c0a39b0 compares |wrap(A+0xc0 - A+0x78)| with 1500, A+0x12c, A+0x12b and
     * mode, and discards the result: no effect. */
    errnoEnd(m);
}

void ai_8c09fc36(AiMem *m, uint32_t A){
    errnoBegin();
    float h = aiRF(m, A + 0x78);
    float d = wrap(aiRF(m, A + 0xd0) - h);
    float a = absf(d);
    if (a > 1024.0f) a = 2048.0f - a;
    float s = aiMsrSin(aiMsr4096ToRad(a));
    float two = 1.0f; two = two + two;
    float p = two * s, r = two + p;
    if (r != r) r = K(0x7fc00000u); /* default NaN, as the oracle (and VFP default-NaN mode) */
    aiWF(m, A + 0xec, r);
    errnoEnd(m);
}

/* the "advance along the main line" tail shared by the junction handler: wrap is decided by
 * A+8, the increment applies to A+4 */
static void advance(AiMem *m, uint32_t A){
    uint32_t base = aiR32(m, G_SEGBASE);
    if (aiR32(m, A + 8) == lastSeg(m, base)) aiW32(m, A + 4, base);
    else aiW32(m, A + 4, aiR32(m, A + 4) + 68u);
}

void ai_8c0a417a(AiMem *m, uint32_t A){
    if (aiR8(m, A + 0x122) != 0) {                 /* leaving a branch */
        aiW8(m, A + 0x122, 0);
        uint32_t s = aiR32(m, A + 4);
        aiW32(m, A + 4, aiR32(m, aiR32(m, s + 0x20)));
        aiW32(m, A + 0xd8, aiR32(m, A + 0x3c));
        aiWF(m, A + 0xdc, 20.0f);
        return;
    }
    int32_t car = aiRS8(m, A + 0x121);
    if (aiR32(m, G_REC + 0x220 + (uint32_t)(car * 0x28c)) != 0) { advance(m, A); return; }
    uint32_t t = aiR32(m, aiR32(m, aiR32(m, A + 4) + 0x20)); /* branch entry segment */
    float width = aiRF(m, t + 0x14) - aiRF(m, t + 0x18);
    float aw = absf(width);
    float a10 = absf(aiRF(m, t + 0x10));
    if (1.0f > aw) { advance(m, A); return; }
    int take = 0;
    if (a10 > 1.0f) {
        float off = aiRF(m, t + 0x10), lat = aiRF(m, A + 0x3c);
        float d = off - lat;
        if (0.0f > d) d = -d;
        float al = absf(lat);
        if (al > d && off + aiRF(m, t + 0x14) > lat && lat > off + aiRF(m, t + 0x18)) take = 1;
    } else if (aiR8(m, A + 0x124) != 0 && ai_8c0a30c8(m, A) != 0 && 20.0f > aiRF(m, A + 0xe8)) {
        take = 1;
    }
    if (take) { aiW32(m, A + 4, t); ai_8c0a412e(m, A); return; }
    advance(m, A);
}

/* ---- tracker composition ---- */
typedef struct { AiMem *m; uint8_t *order[7]; uint32_t addr[7]; int n; } Track;
static uint32_t retailOf(const Track *t, const uint8_t *A){
    for (int k = 1; k <= t->n; k++) if (t->order[k] == A) return t->addr[k];
    return 0;
}
static void hJunction(void *c, uint8_t *A){Track *t = c; ai_8c0a417a(t->m, retailOf(t, A));}
static void hTarget(void *c, uint8_t *A, float p, float q){Track *t = c; ai_8c0a358c(t->m, retailOf(t, A), 1, p, q);}
static void hProgress(void *c, uint8_t *A, float np){        /* 0x8c0a34bc */
    Track *t = c; (void)A;
    AiBrainWorld w; memset(&w, 0, sizeof w);
    w.blocks = A;
    w.startWord = (int32_t)aiR32(t->m, G_START);
    w.word53b388 = (int32_t)aiR32(t->m, G_NOLAP);
    memcpy(aiBrainG(&w, AIG_LAPLEN), aiPtr(t->m, G_LAPLEN, 4), 4);
    aiBrainLapCount(&w, 0, np);
}
static void hAfter(void *c, uint8_t *A){Track *t = c; ai_8c09fc36(t->m, retailOf(t, A));}

void ai_8c0a4346(AiMem *m){
    Track t; memset(&t, 0, sizeof t); t.m = m;
    int32_t n = (int32_t)aiR32(m, G_CARS);
    if (n < 1) return;
    if (n > 6) n = 6;
    t.n = n;
    for (int k = 1; k <= n; k++) {
        t.addr[k] = aiR32(m, G_ORDER + 4u * (uint32_t)k);
        t.order[k] = aiPtr(m, t.addr[k], 0x144);
    }
    float lanes[6];
    for (int k = 0; k < 6; k++) lanes[k] = aiRF(m, G_REC + 0x44 + 0x28cu * (uint32_t)k);
    uint32_t base = aiR32(m, G_SEGBASE);
    AiPath path; memset(&path, 0, sizeof path);
    for (int i = 0; i < m->n; i++)
        if (base - m->r[i].addr < m->r[i].len) {
            path.arena = m->r[i].p; path.arenaAddr = m->r[i].addr;
            path.base = m->r[i].p + (base - m->r[i].addr);
        }
    if (!path.arena) { (void)aiPtr(m, base, 68); return; }
    path.count = (int32_t)aiR32(m, G_SEGCOUNT);
    path.lapLength = aiRF(m, G_LAPLEN);
    AiTrackHooks h = {hJunction, hTarget, hProgress, hAfter, &t};
    aiTrackerStep(&path, t.order, n, lanes, &h);
}
